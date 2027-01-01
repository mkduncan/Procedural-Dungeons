#include "infinite_world_geom_helpers.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"
#include "islwe/release_support/release_support.hpp"
#include "scripted_walk.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <string>

// What `--walk` counts, and its report.
namespace islwe::game {
namespace {

using Vec3 = std::array<float, 3>;
using runtime::InteractiveKind;

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr float kChunkM = 32.768f;
constexpr float kVeiledM = 96.0f; // Farther away nothing differs from the haze.
constexpr float kPlainM = 64.0f;  // Up to here nothing is veiled.
constexpr float kSharpM = 40.0f;  // Up to here a picture tells how far away something is, to half a metre.
constexpr float kHallM = 12.0f;   // A space at least as wide is a hall.
constexpr float kNarrowM = 4.0f;
constexpr int kRaysAcross = 16, kRaysDown = 9;
constexpr std::int64_t kRaysEverySteps = 5;
constexpr std::int64_t kNotesOfAKind = 60;

[[nodiscard]] Vec3 local_m(Vec3Mm p, ChunkCoord3D origin) noexcept {
    return {static_cast<float>(p.x - origin.x * kChunkExtentMm) * 0.001f,
            static_cast<float>(p.y - origin.y * kChunkExtentMm) * 0.001f,
            static_cast<float>(p.z - origin.z * kChunkExtentMm) * 0.001f};
}

[[nodiscard]] Vec3Mm world_mm(const Vec3& p, ChunkCoord3D origin) noexcept {
    return {origin.x * kChunkExtentMm + std::llround(static_cast<double>(p[0]) * 1000.0),
            origin.y * kChunkExtentMm + std::llround(static_cast<double>(p[1]) * 1000.0),
            origin.z * kChunkExtentMm + std::llround(static_cast<double>(p[2]) * 1000.0)};
}

[[nodiscard]] Vec3 along(const Vec3& p, const Vec3& d, float t) noexcept {
    return {p[0] + d[0] * t, p[1] + d[1] * t, p[2] + d[2] * t};
}

[[nodiscard]] float dot(const Vec3& a, const Vec3& b) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

[[nodiscard]] Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// Where the line from `p` by `d` meets a triangle, as a part of the line
[[nodiscard]] std::optional<float> hit(const Vec3& p, const Vec3& d, const Vec3& a, const Vec3& b,
                                       const Vec3& c) noexcept {
    const Vec3 e1{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const Vec3 h = cross(d, e2);
    const float det = dot(e1, h);
    if (std::fabs(det) < 1e-12f) return std::nullopt;
    const float f = 1.0f / det;
    const Vec3 s{p[0] - a[0], p[1] - a[1], p[2] - a[2]};
    const float u = f * dot(s, h);
    if (u < 0.0f || u > 1.0f) return std::nullopt;
    const Vec3 q = cross(s, e1);
    const float v = f * dot(d, q);
    if (v < 0.0f || u + v > 1.0f) return std::nullopt;
    const float t = f * dot(e2, q);
    if (t < 0.0f || t > 1.0f) return std::nullopt;
    return t;
}

// The first of the triangles in a list that a line meets: how far along the line, and the number of its first index
[[nodiscard]] std::optional<std::pair<float, std::size_t>>
first_in_list(const std::vector<render::GpuPresentationVertex>& vertices, const std::vector<std::uint32_t>& indices,
              std::size_t index_count, const Vec3& from, const Vec3& to) {
    const Vec3 d{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    const auto beside = [&](float a, float b, float c, std::size_t k) {
        return std::min({a, b, c}) > std::max(from[k], to[k]) || std::max({a, b, c}) < std::min(from[k], to[k]);
    };
    std::optional<std::pair<float, std::size_t>> best;
    for (std::size_t i = 0; i + 2u < index_count; i += 3u) {
        const auto& a = vertices[indices[i]];
        const auto& b = vertices[indices[i + 1u]];
        const auto& c = vertices[indices[i + 2u]];
        if (beside(a.x, b.x, c.x, 0) || beside(a.z, b.z, c.z, 2) || beside(a.y, b.y, c.y, 1)) continue;
        const auto t = hit(from, d, {a.x, a.y, a.z}, {b.x, b.y, b.z}, {c.x, c.y, c.z});
        if (t && (!best || *t < best->first)) best = std::pair{*t, i};
    }
    return best;
}

[[nodiscard]] std::string kind_name(InteractiveKind kind, std::uint8_t subtype) {
    constexpr std::array<const char*, 6> kFauna{"fish", "salamander", "isopod", "cricket", "bat", "glowworm"};
    switch (kind) {
    case InteractiveKind::NpcExplorer:
        return "person";
    case InteractiveKind::FaunaCreature:
        return kFauna[std::min<std::size_t>(subtype, 5u)];
    case InteractiveKind::HostilePredator:
        return subtype == 0u ? "echo stalker" : "abyssal lurker";
    case InteractiveKind::PortcullisLever:
        return "lever";
    case InteractiveKind::SluiceWheel:
        return "sluice wheel";
    case InteractiveKind::Minecart:
        return "minecart";
    case InteractiveKind::CollectibleArtifact:
    case InteractiveKind::CollectibleMap:
    case InteractiveKind::CollectibleOre:
    case InteractiveKind::CollectibleOil:
        return "thing to take";
    case InteractiveKind::Brazier:
        return "brazier";
    case InteractiveKind::HarvestableFlora:
        return "plant";
    case InteractiveKind::HoistLift:
        return "hoist";
    case InteractiveKind::PressureTrap:
        return "trap";
    }
    return "something";
}

[[nodiscard]] bool walks(InteractiveKind kind) noexcept {
    return kind == InteractiveKind::NpcExplorer || kind == InteractiveKind::FaunaCreature ||
           kind == InteractiveKind::HostilePredator;
}

struct Bitmap {
    std::size_t width{0}, height{0};
    std::vector<std::uint8_t> rgb; // From the upper edge down
};

// A screenshot of the renderer: 24 bits, from the lower edge up
[[nodiscard]] std::optional<Bitmap> read_bmp(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (bytes.size() < 54u) return std::nullopt;
    const auto number = [&bytes](std::size_t at) {
        std::uint32_t n = 0;
        for (std::size_t i = 4; i-- > 0;)
            n = n << 8u | static_cast<std::uint8_t>(bytes[at + i]);
        return static_cast<std::size_t>(n);
    };
    Bitmap b{number(18), number(22), {}};
    const std::size_t first = number(10), line = (b.width * 3u + 3u) / 4u * 4u;
    if (b.width == 0u || b.width > 8'192u || b.height == 0u || b.height > 8'192u) return std::nullopt;
    if (bytes.size() < first + line * b.height) return std::nullopt;
    b.rgb.resize(b.width * b.height * 3u);
    for (std::size_t y = 0; y < b.height; ++y)
        for (std::size_t x = 0; x < b.width; ++x)
            for (std::size_t k = 0; k < 3; ++k)
                b.rgb[(y * b.width + x) * 3u + k] =
                    static_cast<std::uint8_t>(bytes[first + (b.height - 1u - y) * line + x * 3u + 2u - k]);
    return b;
}

// How far away something is in the view of the depth. The shader writes exp(-0.042 * metres) to the power of 2.2, and
// the target puts the curve of sRGB over it. The darkest grey, 0, is everything from 95 m on.
[[nodiscard]] float metres_of(int grey) noexcept {
    const float shown = std::max(static_cast<float>(grey), 0.5f) / 255.0f;
    const float light = shown <= 0.04045f ? shown / 12.92f : std::pow((shown + 0.055f) / 1.055f, 2.4f);
    return -std::log(light) / (2.2f * 0.042f);
}

} // namespace

// ---------------------------------------------------------------------------------------------- Triangles by cells

int TriangleGrid::cell_of(float v) noexcept {
    return std::clamp(static_cast<int>(std::floor((v + kAroundM) / kCellM)), 0, kCells - 1);
}

TriangleGrid::TriangleGrid(const std::vector<render::GpuPresentationVertex>& vertices,
                           const std::vector<std::uint32_t>& indices) {
    triangles_.reserve(indices.size() / 3u);
    for (std::size_t i = 0; i + 2u < indices.size(); i += 3u) {
        std::array<Vec3, 3> t{};
        for (std::size_t k = 0; k < 3; ++k) {
            const auto& v = vertices[indices[i + k]];
            t[k] = {v.x, v.y, v.z};
        }
        triangles_.push_back(t);
    }
    const auto each_cell = [&](std::size_t id, auto&& f) {
        const auto& t = triangles_[id];
        std::array<std::array<int, 2>, 3> r{};
        for (std::size_t k = 0; k < 3; ++k)
            r[k] = {cell_of(std::min({t[0][k], t[1][k], t[2][k]})), cell_of(std::max({t[0][k], t[1][k], t[2][k]}))};
        for (int x = r[0][0]; x <= r[0][1]; ++x)
            for (int y = r[1][0]; y <= r[1][1]; ++y)
                for (int z = r[2][0]; z <= r[2][1]; ++z)
                    f(cell(x, y, z));
    };
    first_.assign(static_cast<std::size_t>(kCells) * kCells * kCells + 1u, 0u);
    for (std::size_t id = 0; id < triangles_.size(); ++id)
        each_cell(id, [&](std::size_t c) { ++first_[c + 1u]; });
    for (std::size_t c = 1; c < first_.size(); ++c)
        first_[c] += first_[c - 1u];
    ids_.resize(first_.back());
    std::vector<std::uint32_t> at(first_.begin(), first_.end() - 1);
    for (std::size_t id = 0; id < triangles_.size(); ++id)
        each_cell(id, [&](std::size_t c) { ids_[at[c]++] = static_cast<std::uint32_t>(id); });
}

std::optional<float> TriangleGrid::first_hit(const Vec3& from, const Vec3& to) const {
    const Vec3 d{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    std::array<std::array<int, 2>, 3> r{};
    for (std::size_t k = 0; k < 3; ++k)
        r[k] = {cell_of(std::min(from[k], to[k])), cell_of(std::max(from[k], to[k]))};
    std::optional<float> best;
    for (int x = r[0][0]; x <= r[0][1]; ++x)
        for (int y = r[1][0]; y <= r[1][1]; ++y)
            for (int z = r[2][0]; z <= r[2][1]; ++z) {
                const std::size_t c = cell(x, y, z);
                for (std::uint32_t i = first_[c]; i < first_[c + 1u]; ++i) {
                    const auto& t = triangles_[ids_[i]];
                    const auto at = hit(from, d, t[0], t[1], t[2]);
                    if (at && (!best || *at < *best)) best = at;
                }
            }
    return best;
}

const TriangleGrid* ScriptedWalk::grid_of(const runtime::InfiniteWorldStreamer& streamer, ChunkCoord3D c) {
    auto mesh = streamer.resident_mesh(c, 0u);
    if (!mesh) return nullptr;
    auto& g = grids_[c];
    if (g.mesh != mesh) {
        g.triangles = std::make_unique<TriangleGrid>(mesh->vertices, mesh->indices);
        g.mesh = std::move(mesh);
        const ChunkCoord3D here = streamer.origin_chunk();
        std::erase_if(grids_, [&](const auto& other) {
            return std::max({std::llabs(other.first.x - here.x), std::llabs(other.first.y - here.y),
                             std::llabs(other.first.z - here.z)}) > 1;
        });
    }
    return grids_[c].triangles.get();
}

ScriptedWalk::MeshHit ScriptedWalk::mesh_hit(const runtime::InfiniteWorldStreamer& streamer, const Vec3& from,
                                             const Vec3& to) {
    const ChunkCoord3D origin = streamer.origin_chunk();
    MeshHit hit;
    for (int i = 0; i < 27; ++i) {
        const std::array<int, 3> o{i % 3 - 1, i / 3 % 3 - 1, i / 9 - 1};
        Vec3 a = from, b = to;
        bool near = true;
        for (std::size_t k = 0; k < 3; ++k) {
            a[k] -= static_cast<float>(o[k]) * kChunkM;
            b[k] -= static_cast<float>(o[k]) * kChunkM;
            near = near && std::max(a[k], b[k]) > -1.0f && std::min(a[k], b[k]) < kChunkM + 1.0f;
        }
        if (!near) continue;
        const auto* const grid = grid_of(streamer, {origin.x + o[0], origin.y + o[1], origin.z + o[2]});
        if (!grid) {
            hit.known = false;
        } else if (const auto at = grid->first_hit(a, b); at && (!hit.at || *at < *hit.at)) {
            hit.at = at;
        }
    }
    return hit;
}

// ---------------------------------------------------------------------------------------------- After a step

void ScriptedWalk::note(const std::string& kind, Vec3Mm at, std::string what) {
    if (++notes_by_kind_[kind] <= kNotesOfAKind) notes_.push_back({step_, kind, at, std::move(what)});
}

void ScriptedWalk::after_step(world::World& w, runtime::InfiniteWorldStreamer& streamer, const PlayState& st,
                              float echo_s) {
    auto& f = now();
    ++f.steps;
    const Vec3Mm eye = player_mm(streamer, st);
    const double moved = flat_m(eye, last_eye_);
    if (moved < 1.0) length_m_ += moved;
    if (step_ % 20 == 0) { // By the second, so that steps to and fro are no way
        const double gone = flat_m(eye, second_ago_);
        if (gone < 8.0 && confined_ == 0) since_hall_m_ += gone;
        second_ago_ = eye;
    }
    farthest_m_ = std::max(farthest_m_, flat_m(eye, first_eye_));
    last_eye_ = eye;
    if (st.fps_ctrl.is_dead && !was_dead_) {
        ++f.deaths;
        note("died", eye, "");
    }
    was_dead_ = st.fps_ctrl.is_dead;
    steps_without_light_ += st.fps_ctrl.lamp_oil <= 0.0f ? 1 : 0;
    lamp_off_since_ = st.fps_ctrl.lantern_lit ? -1 : (lamp_off_since_ < 0 ? step_ : lamp_off_since_);

    std::size_t edits = 0;
    for (const auto& [c, of_chunk] : w.Dcal.sdf_edits)
        edits += of_chunk.size();
    if (edits > edits_before_ && step_ - last_dig_step_ <= 2) ++digs_;
    edits_before_ = edits;

    if (options_.fault == WalkFault::WeakRoofs) {
        for (auto& s : w.Rho.spans)
            if (!spans_.contains(s.id)) s.sigma_ci_mpa = 1;
    }
    if (options_.fault == WalkFault::StoneInAir && step_ - last_stone_step_ >= 600 && step_ % 20 == 0) {
        for (std::int64_t up = 1'400; up <= 6'000; up += 200) {
            const Vec3Mm at{eye.x, eye.y + up, eye.z};
            const ChunkCoord3D c = chunk_at(at);
            if (c != streamer.origin_chunk() || streamer.eval_world_sdf_global_mm(at) < 2.0f) continue;
            w.Dcal.sdf_edits[c].push_back(geometry::SdfEditDelta{
                geometry::SdfEditKind::DepositTalus,
                Vec3Mm{at.x - c.x * kChunkExtentMm, at.y - c.y * kChunkExtentMm, at.z - c.z * kChunkExtentMm}, Vec3Mm{},
                1'200, 0u, 0u, w.Omega.now.ticks});
            last_stone_step_ = step_;
            break;
        }
    }

    if (options_.fault == WalkFault::UndrawnWall) leave_walls_out(streamer, st);

    for (const auto& e : streamer.snapshot_entities()) {
        if (!walks(e.kind)) continue;
        auto& b = known_bodies_[{e.id, e.twin}];
        b.before = b.step == step_ - 1 ? b.pos : e.pos_mm;
        b.pos = e.pos_mm;
        b.step = step_;
    }
    if (step_ % 200 == 199) std::erase_if(known_bodies_, [&](const auto& b) { return b.second.step != step_; });

    count_falls(w, streamer);
    count_heaps(streamer);
    if (step_ % 20 == 0) count_things_in_air(streamer, eye);
    if (step_ % 10 == 5) {
        count_people(streamer, eye);
        feel_space(streamer, eye, echo_s);
    }
    if (!paced() && step_ % 20 == 10) count_loose_parts(streamer);
    if (step_ % 200 == 0) memory_.emplace_back(step_, release_support::process_working_set_bytes());
}

void ScriptedWalk::end_step(const world::World& w, runtime::InfiniteWorldStreamer& streamer, const PlayState& st) {
    if (step_ % 6'000 == 5'999) {
        const Vec3Mm eye = player_mm(streamer, st);
        const auto live = streamer.live_state_hashes();
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%.16s %08x %08x %08x (%lld, %lld, %lld)",
                      hex_encode(w.compute_authoritative_hash()).c_str(), live.creatures, live.props, live.edits,
                      static_cast<long long>(eye.x), static_cast<long long>(eye.y), static_cast<long long>(eye.z));
        states_.emplace_back(step_ + 1, buf);
        std::printf("walk: %lld steps, %.0f m, %zu chunks, %s\n", static_cast<long long>(step_) + 1, length_m_,
                    chunks_seen_.size(), buf);
        std::fflush(stdout);
    }
    ++step_;
    if (step_ == options_.paced_steps) {
        paced_end_us_ = platform::Platform::monotonic_time_us();
        // What was looked at so far depended on how soon a mesh was there.
        places_walked_through_.clear();
        places_stopped_.clear();
        places_not_alike_.clear();
        missing_since_.clear();
    }
}

void ScriptedWalk::count_falls(const world::World& w, runtime::InfiniteWorldStreamer& streamer) {
    for (const auto& s : w.Rho.spans) {
        auto& seen = spans_.try_emplace(s.id, SeenSpan{step_, false}).first->second;
        if (!s.collapsed || seen.fallen) continue;
        seen.fallen = true;
        const std::int64_t age = step_ - seen.since;
        const bool dug = step_ - last_dig_step_ < 1'200 && flat_m(s.center_mm, dig_at_) < 14.0;
        ++(dug ? falls_by_player_ : (age <= 2 ? falls_at_once_ : falls_later_));
        char what[200];
        std::snprintf(what, sizeof(what), "%lld steps after it joined, rock unit %u, span %d mm, safety %.2f%s",
                      static_cast<long long>(age), static_cast<unsigned>(s.rock_unit_id), static_cast<int>(s.span_mm),
                      static_cast<double>(s.safety_factor_q16) / 65536.0, dug ? ", near a place that was dug" : "");
        note("roof fell", s.center_mm, what);
    }
    (void)streamer;
}

// A heap is in the air when there is a gap below each part of it.
void ScriptedWalk::count_heaps(runtime::InfiniteWorldStreamer& streamer) {
    const std::size_t heaps = streamer.talus_mound_count();
    if (heaps == heaps_) return;
    heaps_ = heaps;
    for (const auto& h : streamer.snapshot_rubble_heaps()) {
        if (known_heaps_.contains({h.pos_mm.x, h.pos_mm.y, h.pos_mm.z})) continue;
        if (!streamer.has_cached_plan(h.chunk, false)) continue;
        known_heaps_.insert({h.pos_mm.x, h.pos_mm.y, h.pos_mm.z});
        const auto is_rock = [&](std::int64_t x, std::int64_t y, std::int64_t z) {
            return streamer.eval_world_sdf_global_mm({x, y, z}) < 0.0f;
        };
        constexpr std::int64_t kStepMm = 100, kDeepMm = 8'000;
        int columns = 0, over_air = 0;
        std::int64_t least_gap = std::numeric_limits<std::int64_t>::max();
        for (int i = 0; i < 25; ++i) {
            const std::int64_t x = h.pos_mm.x + (i % 5 - 2) * h.radius_mm * 2 / 5;
            const std::int64_t z = h.pos_mm.z + (i / 5 - 2) * h.radius_mm * 2 / 5;
            std::int64_t bottom = h.pos_mm.y;
            if (!is_rock(x, bottom, z)) continue;
            ++columns;
            while (bottom > h.pos_mm.y - kDeepMm && is_rock(x, bottom, z))
                bottom -= kStepMm;
            std::int64_t floor = bottom;
            while (floor > bottom - kDeepMm && !is_rock(x, floor, z))
                floor -= kStepMm;
            least_gap = std::min(least_gap, bottom - floor);
            if (bottom > h.pos_mm.y - kDeepMm && bottom - floor >= 300) ++over_air;
        }
        if (columns == 0 || over_air < columns) continue;
        int beside = 0;
        for (int i = 0; i < 8; ++i) {
            const double a = static_cast<double>(i) * std::numbers::pi / 4.0,
                         r = static_cast<double>(h.radius_mm) * 1.3;
            beside += is_rock(h.pos_mm.x + std::llround(std::cos(a) * r), h.pos_mm.y,
                              h.pos_mm.z + std::llround(std::sin(a) * r))
                          ? 0
                          : 1;
        }
        if (beside < 6) continue;
        ++heaps_in_air_;
        note("rock in the air", h.pos_mm,
             "radius " + std::to_string(h.radius_mm) + " mm, " + std::to_string(least_gap) + " mm above what is below");
    }
}

bool ScriptedWalk::in_sight(runtime::InfiniteWorldStreamer& streamer, Vec3Mm from, Vec3Mm to) {
    const auto x = static_cast<double>(to.x - from.x), y = static_cast<double>(to.y - from.y),
               z = static_cast<double>(to.z - from.z);
    const double far = std::sqrt(x * x + y * y + z * z);
    for (double t = 100.0; t < far - 150.0;) {
        const double part = t / far;
        const Vec3Mm at{from.x + std::llround(x * part), from.y + std::llround(y * part),
                        from.z + std::llround(z * part)};
        if (!streamer.has_cached_plan(chunk_at(at), false)) return false;
        const float open = streamer.eval_world_sdf_global_mm(at);
        if (open < 0.02f) return false;
        t += std::max(static_cast<double>(open) * 900.0, 100.0);
    }
    return true;
}

void ScriptedWalk::count_things_in_air(runtime::InfiniteWorldStreamer& streamer, Vec3Mm eye) {
    const auto check = [&](const std::string& who, const std::string& kind, Vec3Mm bottom, StableId self) {
        const ChunkCoord3D c = chunk_at(bottom);
        if (flat_m(bottom, eye) > 32.0 || !streamer.has_cached_plan(c, false)) return;
        if (!in_sight(streamer, eye, {bottom.x, bottom.y + 250, bottom.z})) return;
        const auto plan = streamer.ensure_plan(c.x, c.y, c.z);
        if (plan->has_water && static_cast<float>(bottom.y - c.y * kChunkExtentMm) * 0.001f < plan->water_ly + 0.2f)
            return; // It swims
        const bool hangs =
            streamer.eval_collision_sdf_mm({bottom.x, bottom.y - 300, bottom.z}, nullptr, nullptr, self) > 250;
        int& checks = checks_in_air_[who];
        checks = hangs ? checks + 1 : 0;
        if (checks != 3 || !in_air_.insert(who).second) return; // Two seconds: nothing that falls or jumps
        ++in_air_by_kind_[kind];
        note("thing in the air", bottom, kind);
    };
    for (const auto& e : streamer.snapshot_entities()) {
        const bool flies_or_swims = e.kind == InteractiveKind::FaunaCreature && (e.subtype == 0u || e.subtype >= 4u);
        if (!e.active || flies_or_swims || e.kind == InteractiveKind::HoistLift) continue;
        check(std::to_string(e.id.hi) + "." + std::to_string(e.id.lo) + "." + std::to_string(e.twin),
              kind_name(e.kind, e.subtype), e.pos_mm, e.id);
    }
    for (const auto& p : streamer.snapshot_physics_props()) {
        if (!p.active || p.kind == world::PhysicsPropKind::HangingLantern) continue;
        const std::int64_t half =
            p.body.shape == physics::RigidShapeKind::Sphere ? p.body.half_extents_mm.x : p.body.half_extents_mm.y;
        check("prop " + std::to_string(p.body.id), p.kind == world::PhysicsPropKind::SupplyCrate ? "crate" : "boulder",
              {p.body.pos_mm.x, p.body.pos_mm.y - half, p.body.pos_mm.z}, StableId{});
    }
}

void ScriptedWalk::count_people(runtime::InfiniteWorldStreamer& streamer, Vec3Mm eye) {
    std::map<std::string, std::int64_t> now_in_sight;
    for (const auto& e : streamer.snapshot_entities()) {
        if (e.kind != InteractiveKind::NpcExplorer || !e.active || flat_m(e.pos_mm, eye) > 24.0) continue;
        if (!in_sight(streamer, eye, {e.pos_mm.x, e.pos_mm.y + 1'400, e.pos_mm.z})) continue;
        most_of_one_name_ = std::max(most_of_one_name_, ++now_in_sight[e.name]);
        if (flat_m(e.pos_mm, eye) > 8.0) continue;
        if (!persons_.insert({e.id, e.twin}).second) continue;
        ++names_[e.name];
        sentences_.insert(e.speech_or_lore);
    }
}

// How wide the space around the player is, and how it sounds
void ScriptedWalk::feel_space(runtime::InfiniteWorldStreamer& streamer, Vec3Mm eye, float echo_s) {
    constexpr std::size_t kWays = 16;
    constexpr float kFarM = 24.0f;
    std::array<float, kWays> free{};
    for (std::size_t i = 0; i < kWays; ++i) {
        const double a = static_cast<double>(i) * 2.0 * std::numbers::pi / static_cast<double>(kWays);
        float t = 0.0f;
        while (t < kFarM) {
            const Vec3Mm at{eye.x + std::llround(std::cos(a) * static_cast<double>(t) * 1000.0), eye.y,
                            eye.z + std::llround(std::sin(a) * static_cast<double>(t) * 1000.0)};
            if (!streamer.has_cached_plan(chunk_at(at), false)) return;
            const float open = streamer.eval_world_sdf_global_mm(at);
            if (open < 0.05f) break;
            t += std::max(open * 0.95f, 0.1f);
        }
        free[i] = std::min(t, kFarM);
    }
    float least = 2.0f * kFarM, area = 0.0f;
    for (std::size_t i = 0; i < kWays; ++i) {
        least = std::min(least, free[i] + free[(i + kWays / 2u) % kWays]);
        area += 0.5f * free[i] * free[(i + 1u) % kWays] * std::sin(2.0f * std::numbers::pi_v<float> / kWays);
    }
    // As large as the disc of a hall, and the player does not only look into it
    const bool hall = area >= std::numbers::pi_v<float> * 0.25f * kHallM * kHallM && least >= 0.5f * kHallM;
    const bool narrow = !hall && least < kNarrowM;
    auto& e = echo_[narrow ? 0u : (hall ? 1u : 2u)];
    ++e.looks;
    e.least_s = std::min(e.least_s, echo_s);
    e.most_s = std::max(e.most_s, echo_s);
    longest_without_hall_m_ = std::max(longest_without_hall_m_, since_hall_m_);
    if (!hall) return;
    if (before_first_hall_m_ < 0.0) before_first_hall_m_ = length_m_;
    since_hall_m_ = 0.0;
}

// Whether a part of the mesh is a piece of rock with air all around it
void ScriptedWalk::look_at_part(runtime::InfiniteWorldStreamer& streamer, ChunkCoord3D c,
                                const std::vector<Vec3>& corners) {
    Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f}, middle{};
    for (const auto& p : corners)
        for (std::size_t k = 0; k < 3; ++k) {
            low[k] = std::min(low[k], p[k]);
            high[k] = std::max(high[k], p[k]);
            middle[k] += p[k] / static_cast<float>(corners.size());
        }
    for (std::size_t k = 0; k < 3; ++k) // Nothing that the next chunk may hold, and no whole world of its own
        if (low[k] < 0.3f || high[k] > kChunkM - 0.3f || high[k] - low[k] < 0.4f || high[k] - low[k] > 8.0f) return;
    const auto rock = [&](const Vec3& p) { return streamer.eval_world_sdf_global_mm(world_mm(p, c)); };
    if (rock(middle) > -0.05f) return;
    std::size_t at_rock = 0, looked_at = 0;
    for (std::size_t i = 0; i < corners.size(); i += std::max<std::size_t>(1u, corners.size() / 40u)) {
        ++looked_at;
        at_rock += std::fabs(rock(corners[i])) < 0.5f ? 1u : 0u; // The mesh has cells of a metre
    }
    if (at_rock * 10u < looked_at * 9u) return;
    for (std::size_t k = 0; k < 3; ++k) {
        Vec3 before = *std::ranges::min_element(corners, {}, [k](const Vec3& p) { return p[k]; });
        Vec3 behind = *std::ranges::max_element(corners, {}, [k](const Vec3& p) { return p[k]; });
        before[k] -= 0.7f;
        behind[k] += 0.7f;
        if (rock(before) < 0.05f || rock(behind) < 0.05f) return;
    }
    const Vec3Mm at = world_mm(middle, c);
    if (!parts_in_air_.insert({true, {floor_div(at.x, 1'500LL), floor_div(at.y, 1'500LL), floor_div(at.z, 1'500LL)}})
             .second)
        return;
    ++rock_in_air_;
    small_rock_in_air_ += std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]}) < 3.1f ? 1 : 0;
    char what[96];
    std::snprintf(what, sizeof(what), "a piece of %.1f x %.1f x %.1f m that touches nothing",
                  static_cast<double>(high[0] - low[0]), static_cast<double>(high[1] - low[1]),
                  static_cast<double>(high[2] - low[2]));
    note("rock in the air", at, what);
}

// Parts of the mesh of a chunk that touch neither rock nor another part that does. Looks again when the mesh changed.
void ScriptedWalk::count_loose_parts(runtime::InfiniteWorldStreamer& streamer) {
    const ChunkCoord3D c = streamer.origin_chunk();
    const auto mesh = streamer.resident_mesh(c, 0u);
    if (!mesh || mesh == parts_of_) return;
    parts_of_ = mesh;
    parts_looked_at_.insert(c);
    const auto& v = mesh->vertices;
    const auto& idx = mesh->indices;
    std::vector<std::uint32_t> parent(v.size());
    for (std::uint32_t i = 0; i < parent.size(); ++i)
        parent[i] = i;
    const auto root = [&parent](std::uint32_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    std::map<std::array<long, 3>, std::uint32_t> places; // Vertices at the same place belong together
    for (std::uint32_t i = 0; i < v.size(); ++i) {
        const std::array<long, 3> key{std::lround(v[i].x * 500.0f), std::lround(v[i].y * 500.0f),
                                      std::lround(v[i].z * 500.0f)};
        const auto [it, is_new] = places.try_emplace(key, i);
        if (!is_new) parent[root(i)] = root(it->second);
    }
    for (std::size_t i = 0; i + 2u < idx.size(); i += 3u) {
        parent[root(idx[i])] = root(idx[i + 1u]);
        parent[root(idx[i + 1u])] = root(idx[i + 2u]);
    }
    struct Part {
        Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
        std::vector<std::uint32_t> vertices;
        bool held{false};
    };
    std::map<std::uint32_t, Part> parts;
    for (const std::uint32_t i : idx) {
        auto& p = parts[root(i)];
        p.low = {std::min(p.low[0], v[i].x), std::min(p.low[1], v[i].y), std::min(p.low[2], v[i].z)};
        p.high = {std::max(p.high[0], v[i].x), std::max(p.high[1], v[i].y), std::max(p.high[2], v[i].z)};
        p.vertices.push_back(i);
    }
    for (auto& [r, p] : parts) {
        const std::size_t every = std::max<std::size_t>(1u, p.vertices.size() / 40u);
        for (std::size_t i = 0; i < p.vertices.size() && !p.held; i += every) {
            const auto& at = v[p.vertices[i]];
            p.held = streamer.eval_world_sdf_global_mm(world_mm({at.x, at.y, at.z}, c)) < 0.30f;
        }
        if (!p.held) continue;
        std::vector<Vec3> corners;
        corners.reserve(p.vertices.size());
        for (const std::uint32_t i : p.vertices)
            corners.push_back({v[i].x, v[i].y, v[i].z});
        look_at_part(streamer, c, corners);
    }
    const auto touch = [](const Part& a, const Part& b) {
        for (std::size_t k = 0; k < 3; ++k)
            if (a.low[k] > b.high[k] + 0.12f || b.low[k] > a.high[k] + 0.12f) return false;
        return true;
    };
    for (bool more = true; more;) {
        more = false;
        for (auto& [r, p] : parts) {
            if (p.held) continue;
            p.held = std::ranges::any_of(parts, [&](const auto& q) { return q.second.held && touch(p, q.second); });
            more = more || p.held;
        }
    }
    for (const auto& [r, p] : parts) {
        if (p.held) continue;
        const Vec3Mm at = world_mm({(p.low[0] + p.high[0]) * 0.5f, p.low[1], (p.low[2] + p.high[2]) * 0.5f}, c);
        if (!parts_in_air_.insert({false, {floor_div(at.x, 500LL), floor_div(at.y, 500LL), floor_div(at.z, 500LL)}})
                 .second)
            continue;
        ++loose_parts_;
        char what[96];
        std::snprintf(what, sizeof(what), "%.1f x %.1f x %.1f m, %zu triangles",
                      static_cast<double>(p.high[0] - p.low[0]), static_cast<double>(p.high[1] - p.low[1]),
                      static_cast<double>(p.high[2] - p.low[2]), p.vertices.size() / 3u);
        note("drawn part in the air", at, what);
    }
}

// ---------------------------------------------------------------------------------------------- Frames

void ScriptedWalk::frame(float part, float aspect, render::RenderFrameDesc& frame,
                         runtime::InfiniteWorldStreamer& streamer, const PlayState& st) {
    eye_ = {frame.push.camera_pos_mode[0], frame.push.camera_pos_mode[1], frame.push.camera_pos_mode[2]};
    const float cp = std::cos(st.pitch);
    look_ = {std::sin(st.yaw) * cp, std::sin(st.pitch), -std::cos(st.yaw) * cp};
    const float roll = st.fps_ctrl.camera_roll_rad;
    right_ = cross(look_, {std::sin(roll), std::cos(roll), 0.0f});
    const float across = 1.0f / std::sqrt(std::max(dot(right_, right_), 1e-6f));
    right_ = {right_[0] * across, right_[1] * across, right_[2] * across};
    up_ = cross(right_, look_);
    tan_y_ = std::tan(std::clamp(st.user_settings.fov_deg, 55.0f, 105.0f) * (std::numbers::pi_v<float> / 360.0f));
    tan_x_ = tan_y_ * aspect;

    put_in_fault(frame, streamer, st);
    ++now().frames;
    if (part >= 1.0f && step_ % kRaysEverySteps == 0) look_for_chunks(frame, streamer, st);
    count_chunks(frame, streamer, st);
    count_bodies(part, frame, streamer);
    if (part >= 1.0f) count_obstacles(frame, streamer, st);
    if (part >= 1.0f && step_ % 20 == 15) compare_solid_and_drawn(frame, streamer, st);
    ++frame_;
}

// From the eye through a point of the picture: -1 to 1, to the right and up
Vec3 ScriptedWalk::towards(float across, float up) const noexcept {
    const Vec3 d = along(along(look_, right_, across * tan_x_), up_, up * tan_y_);
    const float n = 1.0f / std::sqrt(dot(d, d));
    return {d[0] * n, d[1] * n, d[2] * n};
}

// For two seconds of each minute the mesh around the player has no walls up to 8 m away. It is drawn and measured so.
void ScriptedWalk::leave_walls_out(runtime::InfiniteWorldStreamer& streamer, const PlayState& st) {
    const std::int64_t second = step_ / 20 % 60;
    if ((second == 40 || second == 41) && !whole_mesh_) {
        const ChunkCoord3D c = streamer.origin_chunk();
        whole_mesh_ = streamer.resident_mesh(c, 0u);
        if (!whole_mesh_) return;
        auto cut = std::make_shared<runtime::ChunkMeshEntry>(*whole_mesh_);
        cut->edit_epoch += 1ull << 40u; // Another one for the graphics card
        cut->indices.clear();
        const Vec3Mm eye = player_mm(streamer, st);
        const Vec3 feet = local_m(feet_of(eye, st), c);
        const auto& v = whole_mesh_->vertices;
        const auto& idx = whole_mesh_->indices;
        for (std::size_t i = 0; i + 2u < idx.size(); i += 3u) {
            const auto &p = v[idx[i]], &q = v[idx[i + 1u]], &r = v[idx[i + 2u]];
            const float x = (p.x + q.x + r.x) / 3.0f - feet[0], y = (p.y + q.y + r.y) / 3.0f - feet[1],
                        z = (p.z + q.z + r.z) / 3.0f - feet[2];
            if (y > 0.3f && y < 2.5f && std::hypot(x, z) < 8.0f) continue;
            cut->indices.insert(cut->indices.end(), {idx[i], idx[i + 1u], idx[i + 2u]});
        }
        cut_mesh_ = cut;
        streamer.put_mesh(std::move(cut));
    } else if (second > 41 && whole_mesh_) {
        if (cut_mesh_ && streamer.resident_mesh(whole_mesh_->coord, 0u) == cut_mesh_)
            streamer.put_mesh(std::make_shared<runtime::ChunkMeshEntry>(*whole_mesh_));
        whole_mesh_.reset();
        cut_mesh_.reset();
    }
}

void ScriptedWalk::put_in_fault(render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer,
                                const PlayState& st) {
    const std::int64_t second = step_ / 20 % 60;
    if (options_.fault == WalkFault::TurnedBodies) {
        for (const auto& b : bodies_) {
            if (!walks(b.kind) || b.last <= b.first) continue;
            double mx = 0.0, mz = 0.0;
            for (std::uint32_t i = b.first; i < b.last; ++i) {
                mx += static_cast<double>(frame.world_vertices[i].x);
                mz += static_cast<double>(frame.world_vertices[i].z);
            }
            const auto cx = static_cast<float>(mx / (b.last - b.first)),
                       cz = static_cast<float>(mz / (b.last - b.first));
            for (std::uint32_t i = b.first; i < b.last; ++i) {
                auto& v = frame.world_vertices[i];
                v = {cx - (v.z - cz), v.y, cz + (v.x - cx), -v.nz, v.ny, v.nx, v.u, v.v, v.r, v.g, v.b, v.a};
            }
        }
    } else if (options_.fault == WalkFault::JumpingBodies && frame_ % 3 == 1) {
        for (const auto& b : bodies_)
            for (std::uint32_t i = walks(b.kind) ? b.first : b.last; i < b.last; ++i)
                frame.world_vertices[i].x += 0.4f;
    } else if (options_.fault == WalkFault::MissingChunk && second == 30) {
        std::erase_if(frame.static_chunk_draws, [](const auto& d) {
            return std::fabs(d.offset_m[0]) < 1.0f && std::fabs(d.offset_m[1]) < 1.0f &&
                   std::fabs(d.offset_m[2]) < 1.0f;
        });
    } else if (options_.fault == WalkFault::PaperWall) {
        if (second == 20 && !fault_at_ && wants_forward_) {
            const Vec3Mm feet = feet_of(last_eye_, st);
            fault_yaw_ = st.yaw;
            fault_at_ = Vec3Mm{feet.x + std::llround(static_cast<double>(std::sin(st.yaw)) * 1'500.0), feet.y + 1'000,
                               feet.z - std::llround(static_cast<double>(std::cos(st.yaw)) * 1'500.0)};
        }
        if (second != 20 && second != 21 && second != 22) fault_at_.reset();
        if (fault_at_) {
            const Vec3 p = local_m(*fault_at_, streamer.origin_chunk());
            std::vector<render::GpuPresentationVertex> wall;
            std::vector<std::uint32_t> of_wall;
            runtime::detail::append_box_mesh(wall, of_wall, 0.0f, 0.0f, 0.0f, 1.2f, 1.0f, 0.05f, 2u, 0.5f, 0.4f, 0.3f,
                                             0.0f);
            const float s = std::sin(fault_yaw_), c = std::cos(fault_yaw_);
            const auto base = static_cast<std::uint32_t>(frame.world_vertices.size());
            for (auto v : wall) {
                v = {p[0] + v.x * c - v.z * s,
                     p[1] + v.y,
                     p[2] + v.x * s + v.z * c,
                     v.nx * c - v.nz * s,
                     v.ny,
                     v.nx * s + v.nz * c,
                     v.u,
                     v.v,
                     v.r,
                     v.g,
                     v.b,
                     v.a};
                frame.world_vertices.push_back(v);
            }
            for (auto& i : of_wall)
                i += base;
            frame.world_indices.insert(frame.world_indices.begin(), of_wall.begin(), of_wall.end());
            if (frame.shadow_index_count > 0u) frame.shadow_index_count += static_cast<std::uint32_t>(of_wall.size());
        }
    }
}

// Which chunks the player sees: where lines from the eye end at rock, and where they come to a chunk that is not there.
// The rock is asked only where its mesh is there, so that the look prepares nothing for the game.
void ScriptedWalk::look_for_chunks(const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer,
                                   const PlayState& st) {
    (void)st;
    const ChunkCoord3D origin = streamer.origin_chunk();
    std::set<ChunkCoord3D> there;
    for (const auto& d : frame.static_chunk_draws)
        there.insert({origin.x + std::lround(d.offset_m[0] / kChunkM), origin.y + std::lround(d.offset_m[1] / kChunkM),
                      origin.z + std::lround(d.offset_m[2] / kChunkM)});
    in_view_.clear();
    for (int i = 0; i < kRaysAcross * kRaysDown; ++i) {
        const int across = i % kRaysAcross, down = i / kRaysAcross;
        const Vec3 d = towards(2.0f * (static_cast<float>(across) + 0.5f) / kRaysAcross - 1.0f,
                               2.0f * (static_cast<float>(down) + 0.5f) / kRaysDown - 1.0f);
        ChunkCoord3D c = origin;
        bool ends = false;
        float t = 0.2f;
        for (int k = 0; k < 120 && t < kVeiledM && !ends; ++k) {
            const Vec3Mm p = world_mm(along(eye_, d, t), origin);
            c = chunk_at(p);
            if (!there.contains(c)) {
                const auto mesh = streamer.mesh_presence(c);
                if (mesh.resident == 0u) {
                    ends = true;
                    break;
                }
                there.insert(c);
            }
            const float open = streamer.eval_world_sdf_global_mm(p);
            ends = open < 0.02f;
            t += std::max(open * 0.9f, 0.12f);
        }
        if (!ends) continue;
        auto& seen = in_view_[c];
        if (seen.towards.empty() || static_cast<double>(t) < seen.distance_m) seen.distance_m = static_cast<double>(t);
        seen.towards.push_back(d);
    }
}

void ScriptedWalk::count_chunks(const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer,
                                const PlayState& st) {
    (void)st;
    auto& f = now();
    const ChunkCoord3D origin = streamer.origin_chunk();
    std::set<ChunkCoord3D> drawn;
    for (const auto& d : frame.static_chunk_draws)
        drawn.insert({origin.x + std::lround(d.offset_m[0] / kChunkM), origin.y + std::lround(d.offset_m[1] / kChunkM),
                      origin.z + std::lround(d.offset_m[2] / kChunkM)});
    std::set<ChunkCoord3D> missing;
    bool plain_missing = false;
    for (const auto& [c, seen] : in_view_) {
        const bool in_picture = std::ranges::any_of(seen.towards, [&](const Vec3& d) {
            const float ahead = dot(d, look_);
            return ahead > 0.0f && std::fabs(dot(d, right_)) < ahead * tan_x_ &&
                   std::fabs(dot(d, up_)) < ahead * tan_y_;
        });
        if (!in_picture || drawn.contains(c)) continue;
        const auto mesh = streamer.mesh_presence(c);
        if (mesh.resident != 0u) {
            bool empty = true; // Solid rock, or nothing but air: there is nothing to draw
            for (std::uint8_t lod = 0; lod < 3u && empty; ++lod)
                if (const auto m = streamer.resident_mesh(c, lod)) empty = m->indices.empty();
            if (empty) continue;
        }
        missing.insert(c);
        plain_missing = plain_missing || seen.distance_m < static_cast<double>(kPlainM);
        const bool vanished = drawn_before_.contains(c);
        f.vanished += vanished ? 1 : 0;
        f.missing_around_player += c == origin ? 1 : 0;
        f.missing_west += c.x < origin.x ? 1 : 0;
        f.missing_east += c.x > origin.x ? 1 : 0;
        ++(mesh.resident != 0u ? f.missing_waiting : (mesh.in_work != 0u ? f.missing_in_work : f.missing_not_asked));
        const auto since = missing_since_.try_emplace(c, frame_).first->second;
        f.longest_gap_frames = std::max(f.longest_gap_frames, frame_ - since + 1);
        if (since == frame_ && (vanished || c == origin)) {
            note("chunk missing",
                 world_mm(along(eye_, seen.towards.front(), static_cast<float>(seen.distance_m)), origin),
                 std::string(vanished ? "it was there before, " : "") + std::to_string(std::lround(seen.distance_m)) +
                     " m away");
        } else if (frame_ - since == 60) {
            note("chunk long missing",
                 world_mm(along(eye_, seen.towards.front(), static_cast<float>(seen.distance_m)), origin),
                 std::to_string(std::lround(seen.distance_m)) + " m away for a second, " +
                     (mesh.resident != 0u ? "waits for its upload"
                                          : (mesh.in_work != 0u ? "a worker builds it" : "nobody builds it")));
        }
    }
    std::erase_if(missing_since_, [&](const auto& gap) { return !missing.contains(gap.first); });
    f.missing += static_cast<std::int64_t>(missing.size());
    f.frames_with_missing += missing.empty() ? 0 : 1;
    if (!plain_missing && !in_view_.empty() && complete_after_frames_ < 0) {
        complete_after_frames_ = frame_;
        complete_after_s_ = static_cast<double>(platform::Platform::monotonic_time_us() - start_us_) * 1e-6;
    }
    drawn_before_ = std::move(drawn);
}

// The front of a body is found from what was drawn: how the same body at rest, which looks to -Z, has to be turned.
void ScriptedWalk::count_bodies(float part, const render::RenderFrameDesc& frame,
                                runtime::InfiniteWorldStreamer& streamer) {
    auto& f = now();
    const ChunkCoord3D origin = streamer.origin_chunk();
    for (const auto& b : bodies_) {
        if (!walks(b.kind) || b.last <= b.first) continue;
        const auto known = known_bodies_.find({b.id, b.twin});
        if (known == known_bodies_.end() || known->second.step != step_) continue;
        auto& body = known->second;
        static std::map<StableId, runtime::BodyInPicture> probe_before;
        const auto probe_at = streamer.body_in_picture(b.id, part);
        double mx = 0.0, mz = 0.0;
        const auto n = static_cast<double>(b.last - b.first);
        for (std::uint32_t i = b.first; i < b.last; ++i) {
            mx += static_cast<double>(frame.world_vertices[i].x);
            mz += static_cast<double>(frame.world_vertices[i].z);
        }
        mx /= n;
        mz /= n;
        const double x = mx + static_cast<double>(origin.x * kChunkExtentMm) * 0.001;
        const double z = mz + static_cast<double>(origin.z * kChunkExtentMm) * 0.001;
        const double way_m = flat_m(body.pos, body.before);
        if (body.drawn_frame == frame_ - 1 && way_m > 0.03) {
            ++f.body_frames;
            // A third of a step lies between two frames. Half as much again is for a change of its speed.
            if (std::hypot(x - body.drawn_x, z - body.drawn_z) > way_m * 0.5 + 0.01) ++f.body_jumps;
            if (probe_at && probe_before.contains(b.id) && std::hypot(x - body.drawn_x, z - body.drawn_z) > way_m * 0.5 + 0.01) {
                const auto& from = probe_before[b.id];
                float turned = probe_at->front - from.front;
                while (turned > 3.14159265f) turned -= 6.2831853f;
                while (turned < -3.14159265f) turned += 6.2831853f;
                std::printf("JUMP step %lld part %.2f %s way %.3f m in the step, shape %.3f m on, place %.3f m on, turned by %.1f degrees\n", static_cast<long long>(step_), static_cast<double>(part), kind_name(b.kind, b.subtype).c_str(),
                            way_m, std::hypot(x - body.drawn_x, z - body.drawn_z), flat_m(probe_at->at_mm, from.at_mm), static_cast<double>(turned) * 57.29578);
            }
        }
        if (probe_at) probe_before[b.id] = *probe_at;
        body.drawn_x = x;
        body.drawn_z = z;
        body.drawn_frame = frame_;
        if (part < 1.0f || way_m < 0.02) continue;

        auto& rest = at_rest_[{b.kind, b.subtype}];
        if (rest.empty()) {
            double rx = 0.0, rz = 0.0;
            for (const auto& v : streamer.body_at_rest(b.kind, b.subtype)) {
                rest.push_back({static_cast<double>(v.x), static_cast<double>(v.z)});
                rx += rest.back()[0];
                rz += rest.back()[1];
            }
            for (auto& r : rest)
                r = {r[0] - rx / static_cast<double>(rest.size()), r[1] - rz / static_cast<double>(rest.size())};
        }
        ++f.body_steps;
        if (rest.size() != b.last - b.first) {
            ++f.unknown_body_steps;
            continue;
        }
        double same = 0.0, turned = 0.0;
        for (std::size_t i = 0; i < rest.size(); ++i) {
            const auto& v = frame.world_vertices[b.first + i];
            const double px = static_cast<double>(v.x) - mx, pz = static_cast<double>(v.z) - mz;
            same += rest[i][0] * px + rest[i][1] * pz;
            turned += rest[i][0] * pz - rest[i][1] * px;
        }
        const double angle = std::atan2(turned, same); // (0, -1) turned by it is its front
        const double front_x = std::sin(angle), front_z = -std::cos(angle);
        const double wx = static_cast<double>(body.pos.x - body.before.x) * 0.001 / way_m;
        const double wz = static_cast<double>(body.pos.z - body.before.z) * 0.001 / way_m;
        const double off = std::acos(std::clamp(front_x * wx + front_z * wz, -1.0, 1.0)) * kDegrees;
        const double way = std::atan2(wx, -wz) * kDegrees; // From the north, over the east
        const auto eighth = static_cast<std::size_t>((static_cast<int>(std::lround(way / 45.0)) + 8) % 8);
        constexpr std::array<double, 6> kTo{10.0, 30.0, 60.0, 90.0, 120.0, 150.0};
        ++f.body_error[static_cast<std::size_t>(std::ranges::lower_bound(kTo, off) - kTo.begin())];
        ++f.body_way[eighth];
        if (off <= 10.0) continue;
        ++f.body_steps_wrong;
        ++f.body_way_wrong[eighth];
        if (off > 60.0 && step_ % 20 == 0) {
            char what[120];
            std::snprintf(what, sizeof(what), "%s goes to %.0f degrees, its front is %.0f degrees off",
                          kind_name(b.kind, b.subtype).c_str(), way, off);
            note("body turned wrong", body.pos, what);
        }
    }
}

// The player against what is drawn: the middle of the body went through a triangle, or the player wants to go on and
// does not, and nothing is drawn that could be in the way.
void ScriptedWalk::count_obstacles(const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer,
                                   const PlayState& st) {
    auto& f = now();
    const ChunkCoord3D origin = streamer.origin_chunk();
    const Vec3Mm eye = player_mm(streamer, st);
    const Vec3Mm feet = feet_of(eye, st);
    const float tall = st.fps_ctrl.eye_height_m;
    const std::size_t solid_indices =
        frame.shadow_index_count > 0u ? frame.shadow_index_count : frame.world_indices.size();
    const auto before = body_before_;
    body_before_ = eye;
    if (!before || st.fps_ctrl.is_dead || flat_m(*before, eye) > 1.0) return;

    const float lowest = static_cast<float>(feet.y - origin.y * kChunkExtentMm) * 0.001f;
    if (flat_m(*before, eye) > 0.005) {
        const Vec3 p0 = local_m(*before, origin), p1 = local_m(eye, origin);
        for (const float part : {0.55f, 0.75f, 0.92f}) {
            const Vec3 from{p0[0], lowest + part * tall, p0[2]}, to{p1[0], lowest + part * tall, p1[2]};
            std::string what;
            Vec3 where{};
            if (const auto t = mesh_hit(streamer, from, to).at) {
                where = along(from, {to[0] - from[0], to[1] - from[1], to[2] - from[2]}, *t);
                const float rock = streamer.eval_world_sdf_global_mm(world_mm(where, origin));
                what = std::fabs(rock) < 0.35f ? "rock" : "built or grown";
            } else if (const auto m =
                           first_in_list(frame.world_vertices, frame.world_indices, solid_indices, from, to)) {
                where = along(from, {to[0] - from[0], to[1] - from[1], to[2] - from[2]}, m->first);
                const std::uint32_t vertex = frame.world_indices[m->second];
                what = "loose thing";
                for (const auto& b : bodies_)
                    if (vertex >= b.first && vertex < b.last) what = kind_name(b.kind, b.subtype);
            }
            if (what.empty()) continue;
            const Vec3Mm at = world_mm(where, origin);
            const Cell place{floor_div(at.x, 1'500LL), floor_div(at.y, 3'000LL), floor_div(at.z, 1'500LL)};
            if (places_walked_through_.insert({what, place}).second) {
                ++f.walked_through[what];
                note("walked through", at, what);
            }
            break;
        }
    }

    still_ = wants_forward_ && flat_m(*before, eye) < 0.012 && !st.fps_ctrl.swimming ? still_ + 1 : 0;
    if (still_ != 6) return;
    for (const auto& e : streamer.snapshot_entities())
        if (e.active && flat_m(e.pos_mm, eye) < 1.3) return;
    const float s = std::sin(st.yaw), c = std::cos(st.yaw);
    const float reach = st.fps_ctrl.radius_m + 0.40f;
    const Vec3 middle = local_m(eye, origin);
    for (const float height : {0.12f, 0.30f, 0.50f, 0.80f, 1.10f, 1.40f, 1.70f}) {
        for (const float side : {-0.34f, -0.17f, 0.0f, 0.17f, 0.34f}) {
            const Vec3 from{middle[0] + side * c, lowest + height * tall / 1.68f, middle[2] + side * s};
            const Vec3 to{from[0] + reach * s, from[1], from[2] - reach * c};
            if (const auto mesh = mesh_hit(streamer, from, to); mesh.at || !mesh.known) return;
            if (first_in_list(frame.world_vertices, frame.world_indices, solid_indices, from, to)) return;
        }
    }
    if (!places_stopped_.insert({floor_div(eye.x, 1'500LL), floor_div(eye.y, 3'000LL), floor_div(eye.z, 1'500LL)})
             .second)
        return;
    ++f.stopped_by_nothing;
    std::uint16_t material = 0;
    const Vec3Mm ahead = world_mm({middle[0] + 0.5f * s, middle[1] - 0.5f * tall, middle[2] - 0.5f * c}, origin);
    const auto solid = streamer.eval_collision_sdf_mm(ahead, &material);
    const float rock = streamer.eval_world_sdf_global_mm(ahead);
    char what[120];
    std::snprintf(what, sizeof(what), "half a metre ahead: %lld mm to what is solid, %.0f mm to rock",
                  static_cast<long long>(solid), static_cast<double>(rock) * 1000.0);
    note("stopped by nothing drawn", eye, what);
}

// Around the player, at the height of the knees and of the chest: how far it is to what is solid, and to what is drawn.
// A line along a wall comes near to it long before it meets it, so each of the two is asked at the place of the other.
void ScriptedWalk::compare_solid_and_drawn(const render::RenderFrameDesc& frame,
                                           runtime::InfiniteWorldStreamer& streamer, const PlayState& st) {
    const ChunkCoord3D origin = streamer.origin_chunk();
    if (st.fps_ctrl.is_dead) return;
    auto& f = now();
    ++f.looks_around;
    const std::size_t solid_indices =
        frame.shadow_index_count > 0u ? frame.shadow_index_count : frame.world_indices.size();
    const Vec3Mm eye = player_mm(streamer, st);
    const Vec3 middle = local_m(eye, origin);
    const float lowest = static_cast<float>(feet_of(eye, st).y - origin.y * kChunkExtentMm) * 0.001f;
    constexpr int kWays = 24;
    constexpr float kReachM = 6.0f, kUnlikeM = 0.6f;
    for (int i = 0; i < kWays * 2; ++i) {
        const float a = static_cast<float>(i % kWays) * 2.0f * std::numbers::pi_v<float> / kWays;
        const Vec3 d{std::cos(a), 0.0f, std::sin(a)};
        const Vec3 from{middle[0], lowest + (i < kWays ? 0.55f : 1.25f), middle[2]};
        const Vec3 to = along(from, d, kReachM);
        const auto mesh = mesh_hit(streamer, from, to);
        if (!mesh.known) continue;
        float solid = 0.0f;
        while (solid < kReachM) {
            const auto open =
                static_cast<float>(streamer.eval_collision_sdf_mm(world_mm(along(from, d, solid), origin))) * 0.001f;
            if (open < -0.05f) break;
            solid += std::max(open * 0.9f, 0.04f);
        }
        solid = std::min(solid, kReachM);
        float drawn = mesh.at.value_or(1.0f) * kReachM;
        if (const auto m = first_in_list(frame.world_vertices, frame.world_indices, solid_indices, from, to))
            drawn = std::min(drawn, m->first * kReachM);
        if (std::fabs(solid - drawn) < kUnlikeM) continue;
        const bool only_solid = solid < drawn;
        const Vec3 where = along(from, d, std::min(solid, drawn));
        const Vec3Mm at = world_mm(where, origin);
        if (only_solid) {
            bool near_drawn = false;
            for (int k = 0; k < 27 && !near_drawn; ++k) {
                const std::array<int, 3> o{k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1};
                const Vec3 end{where[0] + static_cast<float>(o[0]) * 0.45f, where[1] + static_cast<float>(o[1]) * 0.45f,
                               where[2] + static_cast<float>(o[2]) * 0.45f};
                near_drawn =
                    k != 13 &&
                    (mesh_hit(streamer, where, end).at.has_value() ||
                     first_in_list(frame.world_vertices, frame.world_indices, solid_indices, where, end).has_value());
            }
            if (near_drawn) continue;
        } else if (streamer.eval_collision_sdf_mm(at) < 300) {
            continue;
        }
        const bool near_body = std::ranges::any_of(streamer.snapshot_entities(), [&](const auto& e) {
            return e.active && flat_m(e.pos_mm, at) < 1.2 && std::llabs(e.pos_mm.y - at.y) < 2'500;
        });
        if (near_body) continue; // Persons and animals have no body that stops anyone for long
        const Cell place{floor_div(at.x, 1'500LL), floor_div(at.y, 3'000LL), floor_div(at.z, 1'500LL)};
        if (!places_not_alike_.insert({only_solid, place}).second) continue;
        const bool rock = std::fabs(streamer.eval_world_sdf_global_mm(at)) < 0.35f;
        if (only_solid) {
            ++f.solid_not_drawn;
        } else {
            ++f.drawn_not_solid[rock ? "rock" : "built or grown"];
        }
        char what[140];
        std::snprintf(what, sizeof(what), "%s at %.1f m, %s %.1f m, %.2f m over the floor%s",
                      only_solid ? "solid" : "drawn", static_cast<double>(std::min(solid, drawn)),
                      only_solid ? "drawn" : "solid", static_cast<double>(std::max(solid, drawn)),
                      static_cast<double>(from[1] - lowest), rock ? ", at rock" : "");
        note(only_solid ? "solid, not drawn" : "drawn, not solid", at, what);
    }
}

// ---------------------------------------------------------------------------------------------- Pictures

bool ScriptedWalk::wants_picture() const noexcept {
    const std::int64_t every = paced() ? options_.paced_picture_every : options_.picture_every;
    return every > 0 && step_ % every == every - 1;
}

// The middle of a picture with the lamp off, between the lines of text, the map and the hands
void ScriptedWalk::count_light(const std::vector<std::uint8_t>& rgb, std::size_t width, std::size_t height) {
    std::int64_t pixels = 0, lit = 0, sum = 0;
    for (std::size_t y = height * 16u / 100u; y < height * 60u / 100u; ++y)
        for (std::size_t x = width * 5u / 100u; x < width * 80u / 100u; ++x) {
            if (std::llabs(static_cast<std::int64_t>(x * 2u) - static_cast<std::int64_t>(width)) < 40 &&
                std::llabs(static_cast<std::int64_t>(y * 2u) - static_cast<std::int64_t>(height)) < 40)
                continue; // The sight
            const std::uint8_t* p = &rgb[(y * width + x) * 3u];
            ++pixels;
            sum += p[0] * 299 + p[1] * 587 + p[2] * 114;
            lit += std::max({p[0], p[1], p[2]}) > 2 ? 1 : 0;
        }
    if (pixels == 0) return;
    const double mean = static_cast<double>(sum) / 1000.0 / static_cast<double>(pixels);
    const double share = static_cast<double>(lit) / static_cast<double>(pixels);
    dark_.push_back({step_, last_eye_, mean, share});
    char what[100];
    std::snprintf(what, sizeof(what), "mean %.1f of 255, %.1f %% of the picture is not black", mean, share * 100.0);
    note("lamp off", last_eye_, what);
}

void ScriptedWalk::picture(runtime::InfiniteWorldStreamer& streamer) {
    const auto seen = read_bmp(picture_file());
    const auto depth = read_bmp(depth_file());
    if (!seen || !depth || seen->rgb.size() != depth->rgb.size()) {
        note("no picture", last_eye_, "");
        return;
    }
    auto& f = now();
    ++f.pictures;
    const ChunkCoord3D origin = streamer.origin_chunk();
    const std::size_t width = depth->width, height = depth->height;
    const auto grey = [&](std::size_t x, std::size_t y) -> int { return depth->rgb[(y * width + x) * 3u]; };
    // The colour that a picture is cleared with is bluish, and the view of the depth is grey.
    const auto is_clear = [&](std::size_t x, std::size_t y) {
        return depth->rgb[(y * width + x) * 3u + 2u] >= grey(x, y) + 5;
    };
    const auto is_middle = [&](std::size_t x, std::size_t y) { // Nothing is written there
        return x >= width / 4u && x < width * 3u / 4u && y >= height / 4u && y < height * 3u / 4u;
    };
    std::int64_t clear = 0, hazy = 0;
    std::array<std::int64_t, 3> haze{};
    int darkest = 255;
    for (std::size_t y = 0; y < height; ++y)
        for (std::size_t x = 0; x < width; ++x) {
            if (is_clear(x, y)) {
                ++clear;
                continue;
            }
            darkest = std::min(darkest, grey(x, y));
            if (grey(x, y) > 0 || !is_middle(x, y)) continue;
            ++hazy;
            for (std::size_t k = 0; k < 3; ++k)
                haze[k] += seen->rgb[(y * width + x) * 3u + k];
        }
    f.pixels += static_cast<std::int64_t>(width * height);
    f.clear_pixels += clear;
    f.pictures_with_clear += clear > 0 ? 1 : 0;
    f.most_clear_pixels = std::max(f.most_clear_pixels, clear);
    f.farthest_drawn_m = std::max(f.farthest_drawn_m, static_cast<double>(metres_of(darkest)));
    const bool dark = lamp_off_since_ >= 0 && step_ - lamp_off_since_ >= 15;
    if (dark) count_light(seen->rgb, width, height);
    if (lamp_off_since_ < 0 && hazy >= 200) {
        std::array<std::int64_t, 80> differs{}; // By two metres
        for (std::size_t y = 0; y < height; ++y)
            for (std::size_t x = 0; x < width; ++x) {
                if (is_clear(x, y) || !is_middle(x, y)) continue;
                std::int64_t most = 0;
                for (std::size_t k = 0; k < 3; ++k)
                    most =
                        std::max<std::int64_t>(most, std::llabs(seen->rgb[(y * width + x) * 3u + k] - haze[k] / hazy));
                if (most > 3) ++differs[static_cast<std::size_t>(metres_of(grey(x, y)) * 0.5f)];
            }
        for (std::size_t i = differs.size(); i-- > 0;) {
            if (differs[i] < 20) continue;
            f.farthest_seen_m = std::max(f.farthest_seen_m, static_cast<double>(i) * 2.0 + 1.0);
            break;
        }
    }

    if (clear > 0) {
        std::printf("EYE step %lld ", static_cast<long long>(step_));
        streamer.probe_eye(eye_[0], eye_[1], eye_[2]);
        std::map<std::string, int> ends;
        for (std::size_t y = 0; y < height; y += clear < 500 ? 1u : 9u)
            for (std::size_t x = 0; x < width; x += clear < 500 ? 1u : 9u) {
                if (!is_clear(x, y)) continue;
                const Vec3 d = towards(2.0f * (static_cast<float>(x) + 0.5f) / static_cast<float>(width) - 1.0f,
                                       1.0f - 2.0f * (static_cast<float>(y) + 0.5f) / static_cast<float>(height));
                float t = 0.2f, open = 1.0f;
                for (int k = 0; k < 3000 && t < 260.0f; ++k) {
                    open = streamer.eval_world_sdf_global_mm(world_mm(along(eye_, d, t), origin));
                    if (open < 0.0f) break;
                    t += std::max(open * 0.9f, 0.05f);
                }
                const ChunkCoord3D c = chunk_at(world_mm(along(eye_, d, t), origin));
                const auto r = std::max({std::llabs(c.x - origin.x), std::llabs(c.y - origin.y), std::llabs(c.z - origin.z)});
                std::string end = open >= 0.0f ? "no rock in 260 m" : "rock " + std::to_string(static_cast<int>(t / 5.0f) * 5) + " m, shell " + std::to_string(r);
                if (open < 0.0f && r <= 3) {
                    std::string lods;
                    for (std::uint8_t lod = 0; lod < 3u; ++lod)
                        if (streamer.resident_mesh(c, lod)) lods += std::to_string(lod);
                    end += lods.empty() ? ", no mesh" : ", lod " + lods;
                    const auto drawn = [&](ChunkCoord3D at) {
                        const int far = static_cast<int>(std::max({std::llabs(at.x - origin.x), std::llabs(at.y - origin.y), std::llabs(at.z - origin.z)}));
                        const int wanted = std::clamp(far - 1, 0, 2);
                        for (int lod = wanted; lod >= 0; --lod) if (streamer.resident_mesh(at, static_cast<std::uint8_t>(lod))) return lod;
                        for (int lod = wanted + 1; lod <= 2; ++lod) if (streamer.resident_mesh(at, static_cast<std::uint8_t>(lod))) return lod;
                        return 9;
                    };
                    if (!lods.empty()) {
                        const Vec3Mm at = world_mm(along(eye_, d, t), origin);
                        bool other = false, none = false;
                        for (int a = 0; a < 3; ++a)
                            for (const std::int64_t side : {-2'600LL, 2'600LL}) {
                                Vec3Mm beside = at;
                                (a == 0 ? beside.x : a == 1 ? beside.y : beside.z) += side;
                                const int there = drawn(chunk_at(beside));
                                none = none || there == 9;
                                other = other || (there != 9 && there != drawn(c));
                            }
                        end += other ? ", at a border of levels" : none ? ", next to a chunk without a mesh" : ", inside";
                    }
                }
                if (open < 0.0f && t < 4.0f) end += streamer.probe_ray(eye_.data(), d.data(), look_.data());
                ++ends[end];
            }
        for (const auto& [end, n] : ends)
            std::printf("CLEAR step %lld %s, %lld pixels: %d x %s\n", static_cast<long long>(step_), paced() ? "paced" : "settled", static_cast<long long>(clear), n, end.c_str());
    }

    // Lines through the rock against how far away the picture is
    std::int64_t through = 0;
    constexpr int kAcross = kRaysAcross * 2, kDown = kRaysDown * 2;
    for (int i = 0; i < kAcross * kDown; ++i) {
        const int across = i % kAcross, down = i / kAcross;
        const float u = (2.0f * (static_cast<float>(across) + 0.5f) / kAcross - 1.0f);
        const float v = (1.0f - 2.0f * (static_cast<float>(down) + 0.5f) / kDown);
        const auto x = static_cast<std::size_t>((u + 1.0f) * 0.5f * static_cast<float>(width));
        const auto y = static_cast<std::size_t>((1.0f - v) * 0.5f * static_cast<float>(height));
        const float shown = is_clear(x, y) ? kVeiledM : std::min(metres_of(grey(x, y)), kVeiledM);
        const float unsure = is_clear(x, y) ? 0.0f : metres_of(grey(x, y)) - metres_of(grey(x, y) + 2);
        const Vec3 d = towards(u, v);
        ++f.rays;
        const float allowed = std::min(shown - std::max({1.5f, shown * 0.10f, unsure}), kSharpM);
        float t = 0.2f;
        bool rock = false;
        for (int k = 0; k < 120 && t < allowed && !rock; ++k) {
            const Vec3Mm at = world_mm(along(eye_, d, t), origin);
            if (streamer.mesh_presence(chunk_at(at)).resident == 0u) break; // Counted as a missing chunk
            const float open = streamer.eval_world_sdf_global_mm(at);
            rock = open < -0.20f; // Deeper than the mesh may differ from the rock
            t += std::max(open * 0.9f, 0.10f);
        }
        if (!rock) continue;
        if (++through != 1) continue;
        char what[100];
        std::snprintf(what, sizeof(what), "rock at %.1f m, the picture shows %s%.1f m", static_cast<double>(t),
                      is_clear(x, y) ? "nothing within " : "", static_cast<double>(shown));
        note("sees through rock", world_mm(along(eye_, d, t), origin), what);
    }
    f.rays_through_rock += through;

    const std::int64_t every = paced() ? options_.paced_picture_every : options_.picture_every;
    const auto keep = [&](const char* kind) {
        char name[64];
        std::snprintf(name, sizeof(name), "%s-%06lld.bmp", kind, static_cast<long long>(step_));
        std::error_code ec;
        std::filesystem::copy_file(picture_file(), options_.out_dir / name,
                                   std::filesystem::copy_options::overwrite_existing, ec);
    };
    if (clear > most_clear_kept_) {
        most_clear_kept_ = clear * 5 / 4;
        keep("clear");
    }
    if (dark) keep("dark");
    if (options_.keep_picture_every > 0 && step_ % options_.keep_picture_every >= options_.keep_picture_every - every) {
        keep("walk");
    }
}

// ---------------------------------------------------------------------------------------------- The report

bool ScriptedWalk::write_report(const Seed128& seed, std::string_view gpu, std::string_view tier) const {
    const auto rounded = [](double v) { return JsonValue(static_cast<std::int64_t>(std::llround(v * 1000.0))); };
    const auto of_figures = [&](const Figures& f, bool with_streaming) {
        JsonValue j = JsonValue::object();
        j["steps"] = f.steps;
        j["frames"] = f.frames;
        j["deaths"] = f.deaths;
        j["stopped_by_nothing_drawn"] = f.stopped_by_nothing;
        JsonValue through = JsonValue::object();
        for (const auto& [what, n] : f.walked_through)
            through[what] = n;
        j["walked_through"] = std::move(through);
        j["looks_around"] = f.looks_around;
        j["solid_not_drawn"] = f.solid_not_drawn;
        JsonValue only_drawn = JsonValue::object();
        for (const auto& [what, n] : f.drawn_not_solid)
            only_drawn[what] = n;
        j["drawn_not_solid"] = std::move(only_drawn);
        JsonValue b = JsonValue::object();
        b["steps"] = f.body_steps;
        b["front_differs_over_10_degrees"] = f.body_steps_wrong;
        b["unknown_shape"] = f.unknown_body_steps;
        constexpr std::array<const char*, 8> kWays{"n", "ne", "e", "se", "s", "sw", "w", "nw"};
        for (std::size_t i = 0; i < kWays.size(); ++i) {
            b["steps_to"][kWays[i]] = f.body_way[i];
            b["wrong_to"][kWays[i]] = f.body_way_wrong[i];
        }
        constexpr std::array<const char*, 7> kErrors{"010", "030", "060", "090", "120", "150", "180"};
        for (std::size_t i = 0; i < kErrors.size(); ++i)
            b["steps_off_by_up_to"][kErrors[i]] = f.body_error[i];
        b["frames"] = f.body_frames;
        b["frames_with_a_jump"] = f.body_jumps;
        j["bodies"] = std::move(b);
        JsonValue p = JsonValue::object();
        p["pictures"] = f.pictures;
        p["with_clear_pixels"] = f.pictures_with_clear;
        p["clear_pixels"] = f.clear_pixels;
        p["most_clear_pixels"] = f.most_clear_pixels;
        p["pixels"] = f.pixels;
        p["lines_of_sight"] = f.rays;
        p["lines_through_rock"] = f.rays_through_rock;
        p["farthest_drawn_mm"] = rounded(f.farthest_drawn_m);
        p["farthest_seen_mm"] = rounded(f.farthest_seen_m);
        j["pictures"] = std::move(p);
        JsonValue c = JsonValue::object();
        c["frames_with_a_missing_chunk"] = f.frames_with_missing;
        c["missing"] = f.missing;
        c["missing_around_the_player"] = f.missing_around_player;
        c["missing_to_the_west"] = f.missing_west;
        c["missing_to_the_east"] = f.missing_east;
        c["missing_waits_for_upload"] = f.missing_waiting;
        c["missing_in_work"] = f.missing_in_work;
        c["missing_not_asked_for"] = f.missing_not_asked;
        c["vanished"] = f.vanished;
        c["longest_gap_frames"] = f.longest_gap_frames;
        j["chunks"] = std::move(c);
        (void)with_streaming;
        return j;
    };
    JsonValue root = JsonValue::object();
    root["version"] = std::string(kEngineVersion);
    root["seed"] = hex_encode(seed);
    root["gpu"] = gpu;
    root["tier"] = tier;
    root["fault"] = static_cast<std::int64_t>(options_.fault);
    root["paced"] = of_figures(figures_[0], true);
    root["settled"] = of_figures(figures_[1], false);

    JsonValue way = JsonValue::object();
    way["steps"] = step_;
    way["length_mm"] = rounded(length_m_);
    way["farthest_from_start_mm"] = rounded(farthest_m_);
    way["chunks"] = static_cast<std::int64_t>(chunks_seen_.size());
    way["places"] = static_cast<std::int64_t>(visited_.size());
    way["goals"] = goals_;
    way["goals_given_up"] = goals_given_up_;
    way["digs"] = digs_;
    way["things_used"] = uses_;
    way["hung_at_the_rock"] = hung_;
    way["did_not_get_out"] = static_cast<std::int64_t>(traps_.size());
    way["steps_without_oil"] = steps_without_light_;
    way["before_the_first_hall_mm"] = rounded(before_first_hall_m_);
    way["longest_without_a_hall_mm"] = rounded(std::max(longest_without_hall_m_, since_hall_m_));
    for (const auto& [at, state] : states_)
        way["states"][std::to_string(at)] = state;
    root["way"] = std::move(way);

    JsonValue rock = JsonValue::object();
    rock["spans"] = static_cast<std::int64_t>(spans_.size());
    rock["fell_when_they_joined"] = falls_at_once_;
    rock["fell_later_by_themselves"] = falls_later_;
    rock["fell_near_a_dig"] = falls_by_player_;
    rock["heaps"] = static_cast<std::int64_t>(known_heaps_.size());
    rock["heaps_in_the_air"] = heaps_in_air_;
    rock["chunks_looked_at_for_parts"] = static_cast<std::int64_t>(parts_looked_at_.size());
    rock["drawn_parts_in_the_air"] = loose_parts_;
    rock["pieces_in_the_air"] = rock_in_air_;
    rock["small_pieces_in_the_air"] = small_rock_in_air_;
    JsonValue things = JsonValue::object();
    for (const auto& [kind, n] : in_air_by_kind_)
        things[kind] = n;
    rock["things_in_the_air"] = std::move(things);
    root["rock"] = std::move(rock);

    JsonValue met = JsonValue::object();
    met["persons"] = static_cast<std::int64_t>(persons_.size());
    met["names"] = static_cast<std::int64_t>(names_.size());
    met["sentences"] = static_cast<std::int64_t>(sentences_.size());
    met["most_of_one_name_in_sight"] = most_of_one_name_;
    for (const auto& [kind, n] : chunks_by_kind_)
        met["chunks"][kind] = n;
    root["met"] = std::move(met);

    JsonValue echo = JsonValue::object();
    constexpr std::array<const char*, 3> kSpaces{"narrow", "hall", "between"};
    for (std::size_t i = 0; i < kSpaces.size(); ++i) {
        echo[kSpaces[i]]["looks"] = echo_[i].looks;
        if (echo_[i].looks == 0) continue;
        echo[kSpaces[i]]["least_milli"] = rounded(static_cast<double>(echo_[i].least_s));
        echo[kSpaces[i]]["most_milli"] = rounded(static_cast<double>(echo_[i].most_s));
    }
    root["echo"] = std::move(echo);

    JsonValue dark = JsonValue::object();
    dark["pictures"] = static_cast<std::int64_t>(dark_.size());
    if (!dark_.empty()) {
        const auto darkest = std::ranges::min_element(dark_, {}, &Dark::mean);
        dark["least_mean_milli"] = rounded(darkest->mean);
        dark["least_lit_share_milli"] = rounded(std::ranges::min_element(dark_, {}, &Dark::lit_share)->lit_share);
    }
    root["lamp_off"] = std::move(dark);

    JsonValue pace = JsonValue::object();
    const auto paced_s = static_cast<double>(paced_end_us_ > start_us_ ? paced_end_us_ - start_us_ : 0u) * 1e-6;
    pace["paced_steps"] = figures_[0].steps;
    pace["paced_seconds_milli"] = rounded(paced_s);
    pace["first_complete_view_frames"] = complete_after_frames_;
    pace["first_complete_view_ms"] = rounded(complete_after_s_);
    root["pace"] = std::move(pace);

    JsonValue memory = JsonValue::array();
    for (const auto& [at, bytes] : memory_) {
        JsonValue m = JsonValue::object();
        m["step"] = at;
        m["mib"] = static_cast<std::int64_t>(bytes >> 20u);
        memory.mutable_array().push_back(std::move(m));
    }
    root["memory"] = std::move(memory);

    JsonValue notes = JsonValue::array();
    for (const auto& n : notes_) {
        JsonValue j = JsonValue::object();
        j["step"] = n.step;
        j["kind"] = n.kind;
        j["x_mm"] = n.at.x;
        j["y_mm"] = n.at.y;
        j["z_mm"] = n.at.z;
        j["what"] = n.what;
        notes.mutable_array().push_back(std::move(j));
    }
    root["notes"] = std::move(notes);
    for (const auto& [kind, n] : notes_by_kind_)
        root["notes_of_a_kind"][kind] = n;

    std::ofstream out(options_.out_dir / "walk.json", std::ios::binary);
    out << root.to_canonical_json() << "\n";
    return static_cast<bool>(out);
}

} // namespace islwe::game

namespace islwe::runtime {
void InfiniteWorldStreamer::probe_eye(float x, float y, float z) {
    const float open = eval_local_sdf(x, y, z);
    std::lock_guard<std::mutex> lk(cache_mtx_);
    std::int64_t d = 0;
    const auto edits = edits_of_locked(origin_chunk_);
    const Vec3Mm eye{std::llround(x * 1000.0f), std::llround(y * 1000.0f), std::llround(z * 1000.0f)};
    const bool own = edits && edits->try_sample_override_mm(eye, d);
    std::printf("eye (%.2f, %.2f, %.2f), %.3f m from rock, which has changed there %d; wanted around %d, fine patch %d of %zu, around %d",
        static_cast<double>(x), static_cast<double>(y), static_cast<double>(z), static_cast<double>(open), own, changed_around_mm_.has_value(), has_fine_patch_locked(),
        hero_lod_mesh_ ? hero_lod_mesh_->indices.size() / 3u : 0u, hero_lod_mesh_ && hero_lod_mesh_->changed_around_mm.has_value());
    if (hero_lod_mesh_ && hero_lod_mesh_->changed_around_mm) std::printf(" (%.2f, %.2f, %.2f)", static_cast<double>(hero_lod_mesh_->changed_around_mm->x) * 0.001, static_cast<double>(hero_lod_mesh_->changed_around_mm->y) * 0.001, static_cast<double>(hero_lod_mesh_->changed_around_mm->z) * 0.001);
    std::printf("\n");
}
std::string InfiniteWorldStreamer::probe_ray(const float* eye, const float* way, const float* look) const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    std::string said;
    const auto cast = [&](const auto& mesh, const char* name) {
        float front = 1e9f, back = 1e9f;
        for (std::size_t i = 0; i + 2u < mesh.indices.size(); i += 3u) {
            const auto& a = mesh.vertices[mesh.indices[i]]; const auto& b = mesh.vertices[mesh.indices[i + 1u]]; const auto& c = mesh.vertices[mesh.indices[i + 2u]];
            const float e1[3] = {b.x - a.x, b.y - a.y, b.z - a.z}, e2[3] = {c.x - a.x, c.y - a.y, c.z - a.z};
            const float p[3] = {way[1] * e2[2] - way[2] * e2[1], way[2] * e2[0] - way[0] * e2[2], way[0] * e2[1] - way[1] * e2[0]};
            const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (std::fabs(det) < 1e-9f) continue;
            const float s[3] = {eye[0] - a.x, eye[1] - a.y, eye[2] - a.z};
            const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
            const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
            const float v = (way[0] * q[0] + way[1] * q[1] + way[2] * q[2]) / det, far = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
            if (u < -1e-4f || v < -1e-4f || u + v > 1.0001f || far <= 0.0f) continue;
            (det > 0.0f ? front : back) = std::min(det > 0.0f ? front : back, far);
        }
        const float ahead = way[0] * look[0] + way[1] * look[1] + way[2] * look[2];
        said += std::string("; ") + name;
        if (front * ahead < 0.03f) said += " before the near plane";
        else if (front < 4.0f) said += " in front of it";
        else if (back < 4.0f) said += " from behind";
        else said += " nowhere";
    };
    if (hero_lod_mesh_ && hero_lod_mesh_->coord == origin_chunk_) cast(*hero_lod_mesh_, "fine patch");
    if (const auto m = mesh_to_draw_locked(origin_chunk_, 0)) cast(*m, "mesh");
    return said;
}
} // namespace islwe::runtime
