#include "loopback_server.hpp"
#include "infinite_world.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace islwe::runtime {

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
inline NativeSocket to_native(std::uintptr_t s) noexcept {
    return static_cast<NativeSocket>(s);
}
inline bool is_invalid_native(NativeSocket s) noexcept {
    return s == INVALID_SOCKET;
}
inline bool ensure_wsa() {
    static bool initialized = []() {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    return initialized;
}
inline void close_sock(std::uintptr_t& s) noexcept {
    if (s != static_cast<std::uintptr_t>(INVALID_SOCKET)) {
        closesocket(static_cast<SOCKET>(s));
        s = static_cast<std::uintptr_t>(INVALID_SOCKET);
    }
}
inline void set_nonblocking(std::uintptr_t s) noexcept {
    u_long mode = 1;
    ioctlsocket(static_cast<SOCKET>(s), static_cast<long>(FIONBIO), &mode);
}
inline bool last_err_would_block() noexcept {
    const int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK;
}
inline std::string format_socket_error(const char* op) {
    return std::string(op) + " failed (WSA error " + std::to_string(WSAGetLastError()) + ")";
}
#else
using NativeSocket = int;
inline NativeSocket to_native(std::uintptr_t s) noexcept {
    return static_cast<NativeSocket>(s);
}
inline bool is_invalid_native(NativeSocket s) noexcept {
    return s < 0;
}
inline bool ensure_wsa() noexcept {
    return true;
}
inline void close_sock(std::uintptr_t& s) noexcept {
    if (s != static_cast<std::uintptr_t>(-1)) {
        close(static_cast<int>(s));
        s = static_cast<std::uintptr_t>(-1);
    }
}
inline void set_nonblocking(std::uintptr_t s) noexcept {
    const int fl = fcntl(static_cast<int>(s), F_GETFL, 0);
    if (fl >= 0) {
        (void)fcntl(static_cast<int>(s), F_SETFL, fl | O_NONBLOCK);
    }
}
inline bool last_err_would_block() noexcept {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}
inline std::string format_socket_error(const char* op) {
    return std::string(op) + " failed (errno " + std::to_string(errno) + ")";
}
#endif

} // namespace

LoopbackQaServer::~LoopbackQaServer() {
    stop();
}

void LoopbackQaServer::disconnect_client() {
    close_sock(client_sock_);
    recv_buf_.clear();
    send_buf_.clear();
}

void LoopbackQaServer::drain_send_buffer() {
    while (client_sock_ != kInvalidSock && !send_buf_.empty()) {
#ifdef _WIN32
        const int chunk = static_cast<int>(std::min<std::size_t>(send_buf_.size(), 65536u));
        const int sent = send(to_native(client_sock_), send_buf_.data(), chunk, 0);
#else
        int flags = 0;
#ifdef MSG_NOSIGNAL
        flags = MSG_NOSIGNAL;
#endif
        const ssize_t sent = send(to_native(client_sock_), send_buf_.data(), send_buf_.size(), flags);
#endif
        if (sent > 0) {
            send_buf_.erase(0, static_cast<std::size_t>(sent));
        } else if (sent < 0 && last_err_would_block()) {
            break;
        } else {
            disconnect_client();
            break;
        }
    }
}

bool LoopbackQaServer::start(std::uint16_t port) {
    stop();
    last_error_.clear();
    if (!ensure_wsa()) {
        last_error_ = "WSAStartup failed";
        return false;
    }

    const NativeSocket raw_s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (is_invalid_native(raw_s)) {
        last_error_ = format_socket_error("socket");
        return false;
    }
    std::uintptr_t s = static_cast<std::uintptr_t>(raw_s);

#ifdef _WIN32
    // Prevent another local process from hijacking the loopback port on Windows
    const int exclusive = 1;
    (void)setsockopt(raw_s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive),
                     sizeof(exclusive));
#else
    const int reuse = 1;
    (void)setsockopt(raw_s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#endif

    // Strictly bind ONLY to 127.0.0.1 (§16.2.1)
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(raw_s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        last_error_ = format_socket_error("bind 127.0.0.1");
        close_sock(s);
        return false;
    }
    if (listen(raw_s, 4) != 0) {
        last_error_ = format_socket_error("listen");
        close_sock(s);
        return false;
    }

    sockaddr_in actual{};
#ifdef _WIN32
    int alen = sizeof(actual);
#else
    socklen_t alen = sizeof(actual);
#endif
    if (getsockname(raw_s, reinterpret_cast<sockaddr*>(&actual), &alen) == 0) {
        bound_port_ = ntohs(actual.sin_port);
    } else {
        bound_port_ = port;
    }

    set_nonblocking(s);
    listen_sock_ = s;
    active_ = true;
    return true;
}

void LoopbackQaServer::stop() {
    disconnect_client();
    close_sock(listen_sock_);
    active_ = false;
    bound_port_ = 0;
}

void LoopbackQaServer::poll(const CommandHandler& handler) {
    if (!active_) return;

    if (client_sock_ == kInvalidSock) {
        const NativeSocket c = accept(to_native(listen_sock_), nullptr, nullptr);
        if (!is_invalid_native(c)) {
#if !defined(_WIN32) && defined(SO_NOSIGPIPE)
            const int nosig = 1;
            (void)setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#endif
            client_sock_ = static_cast<std::uintptr_t>(c);
            set_nonblocking(client_sock_);
            recv_buf_.clear();
            send_buf_.clear();
        }
    }

    if (client_sock_ == kInvalidSock) return;

    // Drain any previously queued replies first
    drain_send_buffer();
    if (client_sock_ == kInvalidSock) return;

    char buf[1024];
    for (int reads = 0; reads < 16 && client_sock_ != kInvalidSock; ++reads) {
        const auto n = recv(to_native(client_sock_), buf, sizeof(buf), 0);
        if (n > 0) {
            const auto got = static_cast<std::size_t>(n);
            if (got > kMaxRecvBufBytes - recv_buf_.size()) {
                // Reject oversized unterminated line / buffer flood immediately
                disconnect_client();
                return;
            }
            recv_buf_.append(buf, got);
            std::size_t nl = 0;
            while ((nl = recv_buf_.find('\n')) != std::string::npos) {
                std::string line = recv_buf_.substr(0, nl);
                recv_buf_.erase(0, nl + 1u);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;

                auto parsed = parse_json(line);
                JsonValue resp = JsonValue::object();
                if (!parsed || !parsed->is_object()) {
                    resp["ok"] = false;
                    resp["error"] = "invalid_ndjson";
                } else if (handler) {
                    resp = handler(*parsed);
                } else {
                    resp["ok"] = true;
                }
                const std::string reply = resp.to_canonical_json() + "\n";
                if (reply.size() > kMaxSendBufBytes - send_buf_.size()) {
                    disconnect_client();
                    return;
                }
                send_buf_.append(reply);
                drain_send_buffer();
                if (client_sock_ == kInvalidSock) return;
            }
        } else if (n == 0) {
            disconnect_client();
            return;
        } else {
            if (!last_err_would_block()) {
                // Hard socket error (e.g. ECONNRESET): close so server never wedges
                disconnect_client();
            }
            return;
        }
    }
}

JsonValue dispatch_qa_command(const JsonValue& cmd, QaDispatchContext& ctx) {
    JsonValue rep = JsonValue::object();
    if (!ctx.world || !ctx.streamer || !ctx.fps_ctrl || !ctx.lx || !ctx.ly || !ctx.lz || !ctx.yaw || !ctx.pitch ||
        !ctx.look_dx || !ctx.look_dy || !ctx.look_dz || !ctx.paused || !ctx.qa_stance_override || !ctx.qa_crouch ||
        !ctx.qa_crawl) {
        rep["ok"] = false;
        rep["error"] = "uninitialized_qa_context";
        return rep;
    }

    auto det_sin_f = [](float rad) noexcept -> float {
        const std::int64_t q = static_cast<std::int64_t>(rad * 65536.0f);
        return static_cast<float>(math::sin_q16(q)) / 65536.0f;
    };
    auto det_cos_f = [](float rad) noexcept -> float {
        const std::int64_t q = static_cast<std::int64_t>(rad * 65536.0f);
        return static_cast<float>(math::cos_q16(q)) / 65536.0f;
    };

    rep["ok"] = true;
    const auto& obj = cmd.as_object();
    const std::string op = (obj.count("op") && obj.at("op").is_string()) ? obj.at("op").as_string() : "status";
    rep["op"] = op;

    if (op == "move") {
        constexpr std::int64_t kMaxMoveMm = 32768; // Clamp single QA move delta to 1 chunk (AP7-E18)
        if (obj.count("dx"))
            *ctx.lx += static_cast<float>(std::clamp(obj.at("dx").as_int(), -kMaxMoveMm, kMaxMoveMm)) * 0.001f;
        if (obj.count("dy"))
            *ctx.ly += static_cast<float>(std::clamp(obj.at("dy").as_int(), -kMaxMoveMm, kMaxMoveMm)) * 0.001f;
        if (obj.count("dz"))
            *ctx.lz += static_cast<float>(std::clamp(obj.at("dz").as_int(), -kMaxMoveMm, kMaxMoveMm)) * 0.001f;
        if (ctx.prev_lx) *ctx.prev_lx = *ctx.lx;
        if (ctx.prev_ly) *ctx.prev_ly = *ctx.ly;
        if (ctx.prev_lz) *ctx.prev_lz = *ctx.lz;
        ctx.streamer->sync_authoritative_body_from_local(*ctx.lx, *ctx.ly, *ctx.lz, *ctx.fps_ctrl);
    } else if (op == "look") {
        if (obj.count("dyaw_mrad")) *ctx.yaw += static_cast<float>(obj.at("dyaw_mrad").as_int()) * 0.001f;
        if (obj.count("dpitch_mrad")) {
            *ctx.pitch =
                std::clamp(*ctx.pitch + static_cast<float>(obj.at("dpitch_mrad").as_int()) * 0.001f, -1.42f, 1.42f);
        }
        *ctx.look_dx = det_sin_f(*ctx.yaw) * det_cos_f(*ctx.pitch);
        *ctx.look_dy = det_sin_f(*ctx.pitch);
        *ctx.look_dz = -det_cos_f(*ctx.yaw) * det_cos_f(*ctx.pitch);
    } else if (op == "stance") {
        // Persisted via qa_stance_override so step_play_fixed_movement honors it (AP7-C14)
        const std::string mode_s =
            (obj.count("mode") && obj.at("mode").is_string()) ? obj.at("mode").as_string() : "walk";
        *ctx.qa_stance_override = (mode_s == "crouch" || mode_s == "crawl");
        *ctx.qa_crouch = (mode_s == "crouch");
        *ctx.qa_crawl = (mode_s == "crawl");
        ctx.fps_ctrl->crouching = *ctx.qa_crouch;
        ctx.fps_ctrl->crawling = *ctx.qa_crawl;
    } else if (op == "pause") {
        *ctx.paused = !(*ctx.paused);
    } else if (op == "hammer_tap") {
        const auto hr = ctx.streamer->strike_survey_hammer(*ctx.lx, *ctx.ly, *ctx.lz, *ctx.look_dx, *ctx.look_dy,
                                                           *ctx.look_dz, false, *ctx.fps_ctrl);
        if (ctx.on_hammer_tap) ctx.on_hammer_tap(hr.hollow_behind, hr.wall_thickness_m, hr.echo_distance_m);
        if (ctx.on_caption) ctx.on_caption(hr.report);
        rep["hammer_echo_mm"] = static_cast<std::int64_t>(hr.echo_distance_m * 1000.0f);
        rep["hollow_behind"] = hr.hollow_behind;
        rep["hit_enemy"] = hr.hit_enemy;
        rep["defeated_enemy"] = hr.defeated_enemy;
        rep["pending_windup"] = hr.pending_windup;
    } else if (op == "sluice") {
        // Distinct sluice-gate actuation (AP7-C15)
        std::string s_msg;
        if (ctx.streamer->toggle_nearest_sluice(*ctx.lx, *ctx.ly, *ctx.lz, &s_msg)) {
            if (ctx.on_sluice_toggle) ctx.on_sluice_toggle();
            if (ctx.on_caption) ctx.on_caption(s_msg);
            rep["sluice_toggled"] = true;
        } else {
            rep["sluice_toggled"] = false;
        }
    } else if (op == "interact") {
        const auto ir = ctx.streamer->try_interact(*ctx.lx, *ctx.ly, *ctx.lz, *ctx.look_dx, *ctx.look_dy, *ctx.look_dz,
                                                   ctx.fps_ctrl);
        if (ir.triggered && ctx.on_caption) ctx.on_caption(ir.prompt_or_status);
        rep["interacted"] = ir.triggered;
    } else if (op == "blaze") {
        const bool placed =
            ctx.streamer->place_chalk_blaze(*ctx.lx, *ctx.ly, *ctx.lz, *ctx.look_dx, *ctx.look_dy, *ctx.look_dz, 0u);
        rep["blaze_placed"] = placed;
    } else if (op == "screenshot") {
        if (!obj.count("path") || !obj.at("path").is_string() || obj.at("path").as_string().empty()) {
            rep["ok"] = false;
            rep["error"] = "invalid_screenshot_path";
        } else if (!ctx.on_request_screenshot) {
            rep["ok"] = false;
            rep["error"] = "screenshot_unsupported";
        } else if (!ctx.on_request_screenshot(obj.at("path").as_string())) {
            rep["ok"] = false;
            rep["error"] = "screenshot_rejected";
        }
    } else if (op == "press_key") {
        if (!obj.count("key") || !obj.at("key").is_string() || obj.at("key").as_string().empty()) {
            rep["ok"] = false;
            rep["error"] = "invalid_key";
        } else if (!ctx.on_press_key) {
            rep["ok"] = false;
            rep["error"] = "press_key_unsupported";
        } else if (!ctx.on_press_key(obj.at("key").as_string())) {
            rep["ok"] = false;
            rep["error"] = "invalid_key";
        }
    } else if (op == "creatures") {
        const ChunkCoord3D oc = ctx.streamer->origin_chunk();
        const bool has_track = obj.count("track_id_lo") && obj.at("track_id_lo").is_int();
        const std::uint64_t track_lo = has_track ? static_cast<std::uint64_t>(obj.at("track_id_lo").as_int()) : 0ull;
        std::vector<WorldInteractiveEntity> ents = ctx.streamer->snapshot_entities();
        std::sort(ents.begin(), ents.end(), [](const WorldInteractiveEntity& a, const WorldInteractiveEntity& b) {
            if (a.id.hi != b.id.hi) return a.id.hi < b.id.hi;
            return a.id.lo < b.id.lo;
        });
        JsonValue arr = JsonValue::array();
        for (const auto& e : ents) {
            if (e.kind != InteractiveKind::FaunaCreature && e.kind != InteractiveKind::HostilePredator) continue;
            if (e.home_chunk != oc) continue;
            const bool is_tracked = has_track && e.id.lo == track_lo;
            if (!e.active && !is_tracked) continue;
            JsonValue row = JsonValue::object();
            row["id_lo"] = static_cast<std::int64_t>(e.id.lo);
            row["kind"] = (e.kind == InteractiveKind::HostilePredator) ? "predator" : "fauna";
            row["name"] = e.name;
            row["active"] = e.active;
            row["hp_milli"] = static_cast<std::int64_t>(std::llround(static_cast<double>(e.hp) * 1000.0));
            row["max_hp_milli"] = static_cast<std::int64_t>(std::llround(static_cast<double>(e.max_hp) * 1000.0));
            row["lx_mm"] = e.pos_mm.x - oc.x * kChunkExtentMm;
            row["ly_mm"] = e.pos_mm.y - oc.y * kChunkExtentMm;
            row["lz_mm"] = e.pos_mm.z - oc.z * kChunkExtentMm;
            arr.mutable_array().push_back(std::move(row));
            if (arr.as_array().size() >= 8u) break;
        }
        rep["creatures"] = std::move(arr);
    } else if (op != "status") {
        rep["ok"] = false;
        rep["error"] = "unknown_op";
    }

    const ChunkCoord3D oc = ctx.streamer->origin_chunk();
    const float feet_y = *ctx.ly - ctx.fps_ctrl->eye_height_m;
    const auto probe_sdf_mm = [&](float dy_m) -> std::int64_t {
        const Vec3Mm p_mm{
            oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(*ctx.lx) * 1000.0)),
            oc.y * kChunkExtentMm +
                static_cast<std::int64_t>(std::llround(static_cast<double>(feet_y + dy_m) * 1000.0)),
            oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(*ctx.lz) * 1000.0))};
        return ctx.streamer->eval_collision_sdf_mm(p_mm);
    };
    rep["cx"] = oc.x;
    rep["cy"] = oc.y;
    rep["cz"] = oc.z;
    rep["lx_mm"] = static_cast<std::int64_t>(*ctx.lx * 1000.0f);
    rep["ly_mm"] = static_cast<std::int64_t>(*ctx.ly * 1000.0f);
    rep["lz_mm"] = static_cast<std::int64_t>(*ctx.lz * 1000.0f);
    rep["yaw_mrad"] = static_cast<std::int64_t>(std::llround(static_cast<double>(*ctx.yaw) * 1000.0));
    rep["pitch_mrad"] = static_cast<std::int64_t>(std::llround(static_cast<double>(*ctx.pitch) * 1000.0));
    rep["frame"] = static_cast<std::int64_t>(ctx.frame_num);
    rep["mouse_captured"] = ctx.mouse_captured;
    rep["controls_hint_visible"] = ctx.controls_hint_visible;
    if (!ctx.guide_step.empty()) {
        rep["guide_active"] = ctx.guide_active;
        rep["guide_complete"] = ctx.guide_complete;
        rep["guide_lamp_done"] = ctx.guide_lamp_done;
        rep["guide_hammer_done"] = ctx.guide_hammer_done;
        rep["guide_beacon_done"] = ctx.guide_beacon_done;
        rep["lantern_lit"] = ctx.lantern_lit;
        rep["has_breadcrumb"] = ctx.has_breadcrumb;
        rep["beacon_active"] = ctx.beacon_active;
        rep["guide_step"] = ctx.guide_step;
        rep["guide_hint_text"] = ctx.guide_hint_text;
    }
    rep["tick"] = ctx.world->Omega.now.ticks;
    rep["paused"] = *ctx.paused || ctx.menu_open;
    rep["menu_open"] = ctx.menu_open;
    rep["startup_continue_prompt"] = ctx.startup_continue_prompt;
    rep["autosave_count"] = static_cast<std::int64_t>(ctx.autosave_count);
    rep["last_caption"] = ctx.last_caption;
    rep["continue_message"] = ctx.continue_message;
    rep["stance"] = *ctx.qa_crawl ? "crawl" : (*ctx.qa_crouch ? "crouch" : "walk");
    rep["hp"] = static_cast<std::int64_t>(ctx.fps_ctrl->health_hp);
    rep["entities"] = static_cast<std::int64_t>(ctx.streamer->active_entity_count());
    rep["sdf_low_mm"] = probe_sdf_mm(0.35f);
    rep["sdf_mid_mm"] = probe_sdf_mm(0.90f);
    rep["sdf_chest_mm"] = probe_sdf_mm(1.45f);
    rep["sdf_head_mm"] = probe_sdf_mm(1.72f);
    rep["sdf_support_mm"] = probe_sdf_mm(-0.12f);
    rep["melee_hits_total"] = static_cast<std::int64_t>(ctx.fps_ctrl->melee_hits_total);
    rep["defeated_predators"] = static_cast<std::int64_t>(ctx.fps_ctrl->defeated_predators);
    return rep;
}

} // namespace islwe::runtime
