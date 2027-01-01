#include "infinite_world_internal.hpp"
#include "infinite_world_places.hpp"
#include "infinite_world_roofs.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace islwe::runtime {

using namespace detail;

namespace {

// The steward and the smith of a settlement of 3.7.0 name what stands there, and nothing else
std::string steward_words(const ChunkPlan& p) {
    std::string words = "Welcome to Khar-Vael Hold!";
    const bool bridge = (p.settlement_district_role == 1u) ? stands(p, kMarketBridge) : stands(p, 0);
    if (bridge) words += " Our arched bridge spans the mill river.";
    if (wheel_drives_hammer(p) && has_wheel(p)) {
        words += " The waterwheel drives the trip-hammer of our forge.";
    } else if (has_wheel(p)) {
        words += " Our waterwheel turns day and night.";
    }
    if (p.settlement_district_role == 0u && stands(p, kHoldSiphon)) words += " The siphon fills the cistern.";
    if (p.settlement_district_role == 1u) words += " You will find the stalls of our market beside the pillars.";
    return words;
}

std::string smith_words(const ChunkPlan& p) {
    if (has_wheel(p) && wheel_drives_hammer(p))
        return "The undershot cavern wheel turns day and night on subterranean river head, driving our iron "
               "trip-hammer "
               "without burning scarce timber!";
    const auto& plots = p.city_plan_v3.districts;
    const bool forge = (p.settlement_district_role == 0u && stands(p, kHoldForge)) ||
                       (p.settlement_district_role == 2u && std::ranges::any_of(plots, [](const auto& d) {
                            return d.kind == generation::constructed::CityDistrictKind::HydraulicForge;
                        }));
    return forge ? "No river drives our hammer, so we swing it by hand and let no coal go to waste."
                 : "I sell my iron here. My forge stands in another hall, where the river turns a wheel.";
}

[[nodiscard]] constexpr std::int64_t abs64(std::int64_t v) noexcept {
    return v < 0 ? -v : v;
}

[[nodiscard]] constexpr std::int64_t max3_i64(std::int64_t a, std::int64_t b, std::int64_t c) noexcept {
    const std::int64_t ab = a > b ? a : b;
    return ab > c ? ab : c;
}

[[nodiscard]] constexpr std::int64_t chebyshev_radius(ChunkCoord3D a, ChunkCoord3D b) noexcept {
    return max3_i64(abs64(a.x - b.x), abs64(a.y - b.y), abs64(a.z - b.z));
}

[[nodiscard]] bool canonical_chunk_less(ChunkCoord3D a, ChunkCoord3D b) noexcept {
    const std::int64_t ra = max3_i64(abs64(a.x), abs64(a.y), abs64(a.z));
    const std::int64_t rb = max3_i64(abs64(b.x), abs64(b.y), abs64(b.z));
    if (ra != rb) return ra < rb;
    return a < b;
}

[[nodiscard]] bool entity_canonical_less(const WorldInteractiveEntity& a, const WorldInteractiveEntity& b) noexcept {
    if (!(a.home_chunk == b.home_chunk)) return canonical_chunk_less(a.home_chunk, b.home_chunk);
    return a.id == b.id ? a.twin < b.twin : a.id < b.id;
}

[[nodiscard]] bool prop_canonical_less(const LivePhysicsProp& a, const LivePhysicsProp& b) noexcept {
    if (!(a.home_chunk == b.home_chunk)) return canonical_chunk_less(a.home_chunk, b.home_chunk);
    return a.body.id == b.body.id ? a.twin < b.twin : a.body.id < b.body.id;
}

[[nodiscard]] bool blaze_canonical_less(const ChalkBlazeMark& a, const ChalkBlazeMark& b) noexcept {
    if (a.player_placed != b.player_placed) return a.player_placed;
    if (a.player_placed) return a.placement_seq < b.placement_seq;
    if (!(a.chunk == b.chunk)) return canonical_chunk_less(a.chunk, b.chunk);
    if (a.symbol != b.symbol) return a.symbol < b.symbol;
    if (a.lx != b.lx) return a.lx < b.lx;
    if (a.ly != b.ly) return a.ly < b.ly;
    return a.lz < b.lz;
}

template <typename T, typename Cmp> void merge_appended_canonical(std::vector<T>& vec, std::size_t old_n, Cmp cmp) {
    if (vec.size() <= old_n) return;
    auto mid = vec.begin() + static_cast<std::ptrdiff_t>(old_n);
    std::sort(mid, vec.end(), cmp);
    if (old_n == 0u || !cmp(*mid, vec[old_n - 1u])) return;
    auto pos = std::lower_bound(vec.begin(), mid, *mid, cmp);
    if (pos == mid) return;
    if (!cmp(*pos, vec.back())) {
        std::rotate(pos, mid, vec.end());
    } else {
        std::inplace_merge(vec.begin(), mid, vec.end(), cmp);
    }
}

[[nodiscard]] std::uint32_t deterministic_chunk_prop_id(std::int64_t gcx, std::int64_t gcy, std::int64_t gcz,
                                                        std::uint32_t local_slot) noexcept {
    auto mix64 = [](std::uint64_t x) noexcept -> std::uint64_t {
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return x ^ (x >> 31);
    };
    std::uint64_t h = mix64(static_cast<std::uint64_t>(gcx) ^ 0x100000001B3ULL);
    h = mix64(h ^ static_cast<std::uint64_t>(gcy));
    h = mix64(h ^ static_cast<std::uint64_t>(gcz));
    h = mix64(h ^ static_cast<std::uint64_t>(local_slot));
    return 0x80000000u | static_cast<std::uint32_t>(h & 0x7FFFFFFFULL);
}

} // namespace

void InfiniteWorldStreamer::set_attached_world(world::World* w) {
    if (w && w->generator() != generator()) {
        std::fprintf(stderr, "[InfiniteWorldStreamer] other generators made this world: build the streamer from it\n");
        std::abort();
    }
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (w == nullptr) {
            if (attached_world_ != nullptr) {
                own_population_ = attached_world_->E.population;
                attached_world_->Rho.rooms_take_falls = false;
            }
            attached_world_ = nullptr;
        } else {
            const bool own_moves_in = attached_world_ == nullptr && w->E.population.empty();
            attached_world_ = w;
            w->Rho.rooms_take_falls = generator() >= config::WorldGenerator::V370;
            history_lies_ = generator() < config::WorldGenerator::V370;
            if (own_moves_in) {
                w->E.population = std::move(own_population_);
            } else {
                // Another world, or the same one after a save was loaded into it
                spawned_entity_chunks_.clear();
                for (const auto& e : population().inhabitants)
                    spawned_entity_chunks_[e.home_chunk] = true;
                for (const auto& t : population().things)
                    spawned_entity_chunks_[t.home_chunk] = true;
                pend_spawn_window_locked();
            }
            own_population_ = {};
        }
    }
    herds_.clear(); // Each world has its own books.
    levels_to_come_.clear();
    route_graph_ = navigation::HierNavGraph{};
    gates_seen_version_ = 0u;
    blasts_felt_up_to_ = w ? w->Theta.next_seq : 0u;
    if (w) {
        geo_ctx_.geothermal_bias_mK_per_m = w->Omega.rules.identity.geothermal_bias_mK_per_m;
        geo_ctx_.karst_solubility_scale_u16 = w->Omega.rules.identity.karst_solubility_scale_u16;
        geo_ctx_.ore_richness_u16 = w->Omega.rules.identity.ore_richness_u16;
    }
}

void InfiniteWorldStreamer::evict_distant_entities_locked() {
    // Keep strictly the deterministic Chebyshev r <= 2 chunk window around origin_chunk_ so
    // entity/prop/blaze residency never depends on worker completion timing or vector-size caps.
    const ChunkCoord3D oc = origin_chunk_;
    auto is_far = [&](ChunkCoord3D hc) noexcept -> bool {
        return std::max({std::llabs(hc.x - oc.x), std::llabs(hc.y - oc.y), std::llabs(hc.z - oc.z)}) > 2LL;
    };
    find_strays_locked();
    population().send_away([&](ChunkCoord3D c) { return !belongs_here_locked(c); });
    chalk_blazes_.erase(std::remove_if(chalk_blazes_.begin(), chalk_blazes_.end(),
                                       [&](const ChalkBlazeMark& b) { return !b.player_placed && is_far(b.chunk); }),
                        chalk_blazes_.end());
    for (auto it = spawned_entity_chunks_.begin(); it != spawned_entity_chunks_.end();) {
        if (!belongs_here_locked(it->first)) {
            it = spawned_entity_chunks_.erase(it);
        } else {
            ++it;
        }
    }
}

void InfiniteWorldStreamer::sort_canonical_entities_and_props_locked() {
    std::ranges::sort(population().inhabitants, entity_canonical_less);
    std::ranges::sort(population().things, prop_canonical_less);
    std::sort(chalk_blazes_.begin(), chalk_blazes_.end(), blaze_canonical_less);
}

void InfiniteWorldStreamer::pend_spawn_window_locked() {
    if (rooms_come_when_asked_) return;
    for (const auto& [cc, slot] : plans_) {
        if (!slot.plan) continue;
        if (belongs_here_locked(cc) && !spawned_entity_chunks_.count(cc)) {
            pending_spawn_chunks_.insert(cc);
        }
    }
}

// Before the game runs, and when it puts the player somewhere else, a room comes because something looks at it.
void InfiniteWorldStreamer::pend_room_looked_at_locked(ChunkCoord3D room) {
    if (rooms_come_when_asked_ && in_async_frame_loop_.load(std::memory_order_relaxed)) return;
    if (!detail::g_in_async_job_dispatch && !spawned_entity_chunks_.contains(room) && belongs_here_locked(room))
        pending_spawn_chunks_.insert(room);
}

// Creatures are to stand in the rooms around the player before the player is near enough to see them. The rooms beside
// that of the player come at once. Those above and below come one in each step, the first a second after it was asked
// for. By then the workers have its plan; if they have not, the step waits for it, so that it comes when it should.
void InfiniteWorldStreamer::ask_for_rooms_locked(std::vector<ChunkCoord3D>& now, std::vector<ChunkCoord3D>& later) {
    constexpr std::uint8_t kLeadSteps = 20, kLatest = 250;
    const auto missing = [&](ChunkCoord3D c) {
        return !spawned_entity_chunks_.contains(c) && !pending_spawn_chunks_.contains(c);
    };
    const ChunkCoord3D o = origin_chunk_;
    std::erase_if(rooms_due_,
                  [&](const auto& room) { return !belongs_here_locked(room.first) || !missing(room.first); });
    std::uint8_t last = kLeadSteps - 1u;
    for (auto& [c, steps] : rooms_due_) {
        if (--steps == 0u) now.push_back(c);
        last = std::max(last, steps);
    }
    std::erase_if(rooms_due_, [](const auto& room) { return room.second == 0u; });

    std::vector<std::pair<std::int64_t, ChunkCoord3D>> asked;
    for (std::int64_t dz = -kRoomsAround; dz <= kRoomsAround; ++dz)
        for (std::int64_t dy = -kRoomsAround; dy <= kRoomsAround; ++dy)
            for (std::int64_t dx = -kRoomsAround; dx <= kRoomsAround; ++dx) {
                const ChunkCoord3D c{o.x + dx, o.y + dy, o.z + dz};
                if (dy != 0 && missing(c) && !rooms_due_.contains(c) && !std::ranges::contains(now, c))
                    asked.emplace_back(chebyshev_radius(c, o), c);
            }
    std::ranges::sort(asked);
    for (const auto& [distance, c] : asked) {
        if (last < kLatest) ++last;
        rooms_due_[c] = last;
    }
    for (const auto& [c, steps] : rooms_due_)
        if (steps <= kLeadSteps) later.push_back(c);
}

void InfiniteWorldStreamer::reconcile_spawn_window_locked() {
    evict_distant_entities_locked();
    pend_spawn_window_locked();
    flush_pending_spawns_locked(true);
    sort_canonical_entities_and_props_locked();
}

void InfiniteWorldStreamer::flush_pending_spawns_locked(bool drain_all) {
    if (pending_spawn_chunks_.empty()) return;
    const ChunkCoord3D oc = origin_chunk_;
    auto radius_from_origin = [&](const ChunkCoord3D& cc) noexcept -> std::int64_t { return chebyshev_radius(cc, oc); };
    const bool limit_async = in_async_frame_loop_.load(std::memory_order_relaxed) && !drain_all;
    if (!limit_async) {
        evict_distant_entities_locked();
    }
    if (limit_async) {
        // Zero-allocation O(pending) scan: pick the single nearest unspawned chunk (tie-broken by ChunkCoord3D)
        // so every async commit barrier spawns at most 1 chunk total (§7.4 #2).
        bool found_best = false;
        std::int64_t best_r = 0;
        ChunkCoord3D best_cc{};
        for (auto it = pending_spawn_chunks_.begin(); it != pending_spawn_chunks_.end();) {
            const ChunkCoord3D cc = *it;
            const std::int64_t r = radius_from_origin(cc);
            if (spawned_entity_chunks_.count(cc) || !belongs_here_locked(cc)) {
                it = pending_spawn_chunks_.erase(it);
                continue;
            }
            if (!found_best || r < best_r) {
                found_best = true;
                best_r = r;
                best_cc = cc;
            }
            ++it;
        }
        bool spawned_any = false;
        const std::size_t n_ent0 = population().inhabitants.size();
        const std::size_t n_prop0 = population().things.size();
        const std::size_t n_blaze0 = chalk_blazes_.size();
        if (found_best) {
            pending_spawn_chunks_.erase(best_cc);
            if (!spawned_entity_chunks_.count(best_cc)) {
                if (auto it = plans_.find(best_cc); it != plans_.end() && it->second.plan) {
                    spawn_chunk_entities_locked(it->second.plan);
                    spawned_any = true;
                }
            }
        }
        if (spawned_any) {
            merge_appended_canonical(population().inhabitants, n_ent0, entity_canonical_less);
            merge_appended_canonical(population().things, n_prop0, prop_canonical_less);
            merge_appended_canonical(chalk_blazes_, n_blaze0, blaze_canonical_less);
        }
        return;
    }

    std::vector<ChunkCoord3D> ordered;
    ordered.reserve(pending_spawn_chunks_.size());
    for (auto it = pending_spawn_chunks_.begin(); it != pending_spawn_chunks_.end();) {
        const ChunkCoord3D cc = *it;
        if (spawned_entity_chunks_.count(cc) || !belongs_here_locked(cc)) {
            it = pending_spawn_chunks_.erase(it);
        } else {
            ordered.push_back(cc);
            ++it;
        }
    }
    std::sort(ordered.begin(), ordered.end(), [&](const ChunkCoord3D& a, const ChunkCoord3D& b) {
        const auto ra = radius_from_origin(a);
        const auto rb = radius_from_origin(b);
        if (ra != rb) return ra < rb;
        return a < b;
    });
    bool spawned_any = false;
    for (const auto& cc : ordered) {
        if (!spawned_entity_chunks_.count(cc)) {
            if (auto it = plans_.find(cc); it != plans_.end() && it->second.plan) {
                spawn_chunk_entities_locked(it->second.plan);
                spawned_any = true;
            }
        }
        pending_spawn_chunks_.erase(cc);
    }
    if (spawned_any) sort_canonical_entities_and_props_locked();
}

namespace {

constexpr std::uint64_t kSouthLeverIds = 0xC000ull;
constexpr std::uint64_t kNorthLeverIds = 0xC001ull;
constexpr std::uint64_t kEmblemIds = 0xD0C0ull;

// The id of the `n`th thing of its kind in a chunk. The number stands above the kind: added to the chunk's own number
// alone it gave the id of the same thing one chunk further north or south.
constexpr StableId numbered_id(std::uint64_t kind, std::uint32_t n, std::uint64_t in_chunk) noexcept {
    return StableId{kind | (static_cast<std::uint64_t>(n) + 1u) << 16, in_chunk};
}

} // namespace

std::uint64_t InfiniteWorldStreamer::entity_id_base(ChunkCoord3D c) const noexcept {
    const std::int64_t gcx = c.x + macro_shift_.x * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t gcy = c.y + macro_shift_.y * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t gcz = c.z + macro_shift_.z * static_cast<std::int64_t>(kChunksPerMacroAxis);
    return (static_cast<std::uint64_t>(gcx & 0xFFFF) << 32) ^ (static_cast<std::uint64_t>(gcy & 0xFFFF) << 16) ^
           static_cast<std::uint64_t>(gcz & 0xFFFF);
}

StableId InfiniteWorldStreamer::gate_entry_id(ChunkCoord3D c) const noexcept {
    return numbered_id(kSouthLeverIds, 0u, entity_id_base(c) + 30u);
}

StableId InfiniteWorldStreamer::id_before_3_5(StableId id) noexcept {
    return StableId{id.hi & 0xFFFFull, id.lo};
}

bool InfiniteWorldStreamer::gate_open_locked(ChunkCoord3D c) const {
    const auto it = gate_open_states_.find(c);
    return it != gate_open_states_.end() && it->second;
}

void InfiniteWorldStreamer::set_gate_open_locked(ChunkCoord3D c, bool open) {
    gate_open_states_[c] = open;
    gates_moving_.erase(c);
    for (auto& e : population().inhabitants) {
        if (e.kind == InteractiveKind::PortcullisLever && e.home_chunk == c) e.toggled = open;
    }
}

void InfiniteWorldStreamer::start_gate_locked(ChunkCoord3D c, bool open) {
    const std::int64_t way_us = gate_way_us_locked(c);
    set_gate_open_locked(c, open);
    gates_moving_[c] = way_us;
}

std::int64_t InfiniteWorldStreamer::gate_way_us_locked(ChunkCoord3D c) const {
    if (const auto it = gates_moving_.find(c); it != gates_moving_.end()) return it->second;
    return gate_open_locked(c) ? kGateWayUs : 0LL;
}

std::map<ChunkCoord3D, bool> InfiniteWorldStreamer::fully_open_gates_locked() const {
    std::map<ChunkCoord3D, bool> gates = gate_open_states_;
    for (const auto& [c, way_us] : gates_moving_)
        gates[c] = false;
    return gates;
}

namespace {

Vec3Mm local_mm(ChunkCoord3D c, Vec3Mm at) noexcept {
    return {at.x - c.x * kChunkExtentMm, at.y - c.y * kChunkExtentMm, at.z - c.z * kChunkExtentMm};
}

// The player can move while they are half their width away from a wall, and are pushed to their full width from it. Who
// only leans on a gate does not stand in it.
std::int64_t player_reach_in_gate_mm(const physics::CharacterBody& body) noexcept {
    return body.radius_mm / 2 + 60;
}

} // namespace

bool InfiniteWorldStreamer::creature_in_gate_locked(const SolidColliderMm& shut, ChunkCoord3D c) const {
    return std::ranges::any_of(population().inhabitants, [&](const WorldInteractiveEntity& e) {
        const bool creature = e.kind == InteractiveKind::NpcExplorer || e.kind == InteractiveKind::HostilePredator ||
                              e.kind == InteractiveKind::FaunaCreature;
        return creature && e.active && stands_in_gate(shut, local_mm(c, e.pos_mm), e.radius_mm, 2LL * e.half_h_mm);
    });
}

void InfiniteWorldStreamer::step_gates(Vec3Mm player_mm, const FpsControllerState& ctrl, float dt,
                                       LivingWorldAudioEvents* events) {
    std::vector<ChunkCoord3D> moving;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& [c, way_us] : gates_moving_)
            moving.push_back(c);
    }
    const std::int64_t step_us = std::llround(static_cast<double>(dt) * 1.0e6);
    for (const ChunkCoord3D c : moving) {
        const auto plan = ensure_plan(c.x, c.y, c.z);
        const SolidColliderMm* shut = shut_gate_of(*plan);
        std::lock_guard<std::mutex> lk(cache_mtx_);
        const auto it = gates_moving_.find(c);
        if (it == gates_moving_.end()) continue;
        if (shut == nullptr || std::max({std::llabs(c.x - origin_chunk_.x), std::llabs(c.y - origin_chunk_.y),
                                         std::llabs(c.z - origin_chunk_.z)}) > 1) {
            gates_moving_.erase(it); // Out of sight it is where it was going
            continue;
        }
        const Vec3Mm room_mm{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
        // While something stands under a falling gate, it stops
        auto anything_under = [&]() {
            const auto eye_mm = std::llround(static_cast<double>(ctrl.eye_height_m) * 1000.0);
            if (!ctrl.free_fly &&
                stands_in_gate(*shut, local_mm(c, Vec3Mm{player_mm.x, player_mm.y - eye_mm, player_mm.z}),
                               player_reach_in_gate_mm(auth_char_body_), eye_mm + 150LL)) {
                return true;
            }
            return creature_in_gate_locked(*shut, c) ||
                   std::ranges::any_of(population().inhabitants,
                                       [&](const WorldInteractiveEntity& e) {
                                           return e.active && e.kind == InteractiveKind::Minecart &&
                                                  stands_in_gate(*shut, local_mm(c, e.pos_mm), e.radius_mm,
                                                                 2LL * e.half_h_mm);
                                       }) ||
                   std::ranges::any_of(population().things, [&](const LivePhysicsProp& p) {
                       const Vec3Mm half = p.body.half_extents_mm;
                       return p.active && !p.has_tether &&
                              stands_in_gate(
                                  *shut,
                                  local_mm(c, Vec3Mm{p.body.pos_mm.x, p.body.pos_mm.y - half.y, p.body.pos_mm.z}),
                                  std::max(half.x, half.z), 2LL * half.y);
                   });
        };
        const bool open = gate_open_locked(c);
        const std::int64_t before_us = it->second;
        if (open)
            it->second = std::min(kGateWayUs, it->second + step_us);
        else if (!anything_under())
            it->second = std::max<std::int64_t>(0LL, it->second - step_us);
        if (events != nullptr) {
            events->gate_moving = events->gate_moving || it->second != before_us;
            events->gate_pos_mm =
                Vec3Mm{room_mm.x + shut->local_mm.x,
                       room_mm.y + shut->local_mm.y - shut->half_extents_mm.y + gate_lift_mm(*shut, it->second),
                       room_mm.z + shut->local_mm.z};
        }
        if (it->second == (open ? kGateWayUs : 0LL)) {
            if (events != nullptr) events->gate_came_to_rest = true;
            gates_moving_.erase(it);
        }
    }
}

// The save says only that a gate is shut. If the player or a creature stands under it, it hangs above them again, and
// falls when they have gone.
void InfiniteWorldStreamer::hold_gates_over_bodies() {
    std::vector<ChunkCoord3D> shut_gates;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& e : population().inhabitants) {
            if (e.kind == InteractiveKind::PortcullisLever && !e.toggled &&
                std::find(shut_gates.begin(), shut_gates.end(), e.home_chunk) == shut_gates.end()) {
                shut_gates.push_back(e.home_chunk);
            }
        }
    }
    const QuantizedWorldPoint feet = auth_char_body_.pos;
    for (const ChunkCoord3D c : shut_gates) {
        const auto plan = ensure_plan(c.x, c.y, c.z);
        const SolidColliderMm* shut = shut_gate_of(*plan);
        if (shut == nullptr) continue;
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (gate_open_locked(c)) continue;
        const bool player = auth_body_synced_ &&
                            stands_in_gate(*shut, local_mm(c, Vec3Mm{feet.x_mm, feet.y_mm, feet.z_mm}),
                                           player_reach_in_gate_mm(auth_char_body_), auth_char_body_.eye_offset_mm);
        if (!player && !creature_in_gate_locked(*shut, c)) continue;
        gate_open_states_[c] = false;
        gates_moving_[c] = kGateWayUs;
    }
}

// Saves from before 3.5 have entries of the levers and emblems of a gate instead of the gate's own, and one that says
// that it is open is right.
std::optional<bool> InfiniteWorldStreamer::saved_gate_open_locked(const world::World& w, ChunkCoord3D c) const {
    const auto& doors = w.Dcal.door_states;
    if (const auto own = doors.find(gate_entry_id(c)); own != doors.end()) return own->second;
    std::optional<bool> open;
    for (const auto& e : population().inhabitants) {
        if (!(e.home_chunk == c) || (e.kind != InteractiveKind::PortcullisLever && !is_gate_emblem(e))) continue;
        if (const auto old = doors.find(id_before_3_5(e.id)); old != doors.end())
            open = open.value_or(false) || old->second;
    }
    return open;
}

bool InfiniteWorldStreamer::is_gate_emblem(const WorldInteractiveEntity& e) noexcept {
    return e.kind == InteractiveKind::CollectibleArtifact && (e.id.hi & 0xFFFFull) == kEmblemIds;
}

// What the save says about a thing that was wedged, taken or killed
void InfiniteWorldStreamer::restore_saved_state(const world::World& w, WorldInteractiveEntity& e) {
    for (const StableId id : {e.id, id_before_3_5(e.id)}) {
        if (const auto door = w.Dcal.door_states.find(id); door != w.Dcal.door_states.end()) {
            if (e.kind != InteractiveKind::PortcullisLever) e.toggled = door->second;
            break;
        }
    }
    for (const auto& known : w.E.entities) {
        if ((known.id == e.id || known.id == id_before_3_5(e.id)) && known.health_hp <= 0) {
            e.active = false;
            break;
        }
    }
}

namespace {

bool lies_in_place(InteractiveKind kind) {
    switch (kind) {
    case InteractiveKind::CollectibleArtifact:
    case InteractiveKind::CollectibleMap:
    case InteractiveKind::CollectibleOre:
    case InteractiveKind::CollectibleOil:
    case InteractiveKind::HarvestableFlora:
    case InteractiveKind::PressureTrap:
    case InteractiveKind::SluiceWheel:
        return true;
    default:
        return false;
    }
}

} // namespace

void InfiniteWorldStreamer::spawn_chunk_entities_locked(std::shared_ptr<const ChunkPlan>& planned) {
    if (spawned_entity_chunks_.count(planned->coord) || !belongs_here_locked(planned->coord)) return;
    if (!planned->speleothems_ready) { // Its animals look for room between its dripstones.
        auto upgraded = std::make_shared<ChunkPlan>(*planned);
        populate_plan_speleothems(*upgraded);
        planned = std::move(upgraded);
        plan_state_epoch_.fetch_add(1u, std::memory_order_release);
    }
    const ChunkPlan& plan = *planned;
    spawned_entity_chunks_[plan.coord] = true;
    std::vector<WorldInteractiveEntity>& inhabitants = population().inhabitants;
    std::vector<LivePhysicsProp>& things = population().things;
    const std::size_t first_new_entity = inhabitants.size();
    const std::size_t first_new_thing = things.size();

    const auto c = plan.coord;
    const std::int64_t gcx = c.x + macro_shift_.x * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t gcy = c.y + macro_shift_.y * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t gcz = c.z + macro_shift_.z * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::uint64_t id_base = entity_id_base(c);

    // 1. Culturally-authentic NPC Surveyor / Miner / Warden across archetypes
    const bool landmark =
        (plan.archetype == ChunkArchetype::AncientDungeon || plan.archetype == ChunkArchetype::SubterraneanSettlement);
    if (landmark || keyed_unit(world_key_, macro_shift_, c.x, c.y, c.z, 701u) < 0.35f) {
        WorldInteractiveEntity npc{};
        npc.id = StableId{0xA000ull, id_base + 1u};
        npc.home_chunk = c;
        npc.kind = InteractiveKind::NpcExplorer;
        if (plan.archetype == ChunkArchetype::AncientDungeon) {
            npc.subtype = 2u; // Warden
            npc.name = "Ironwatch Sentinel";
            npc.speech_or_lore = "Hold the lamp high. Beyond the north arch lies a blind Echo Stalker, and a "
                                 "secret vault hides behind these stone walls.";
        } else if (plan.archetype == ChunkArchetype::DelverMine) {
            npc.subtype = 0u; // Delver
            npc.name = "Master Delver Khar-Bram";
            npc.speech_or_lore = "Rich sulfide seam on these walls! Watch for rock lurkers in dark stopes, and tap "
                                 "stone with your hammer.";
        } else if (plan.archetype == ChunkArchetype::SubterraneanSettlement) {
            npc.subtype = 0u; // Hold-Steward
            npc.name = "Hold-Steward Brenna of Khar-Vael";
            npc.speech_or_lore = "Welcome to Khar-Vael Hold! Our arched bridge spans the mill river, the waterwheel "
                                 "drives our trip-hammer forge, and the siphon fills the cistern.";
            if (generator() >= config::WorldGenerator::V370) npc.speech_or_lore = steward_words(plan);
        } else {
            npc.subtype = 1u; // Deepfolk
            npc.name = "Deepfolk Cartographer Sael-Nai";
            npc.speech_or_lore =
                "Listen to the water echo. Blind cavefish and giant isopods gather where clean springs well up.";
        }
        const float off_x = (plan.archetype == ChunkArchetype::AncientDungeon)
                                ? 2.6f
                                : ((plan.archetype == ChunkArchetype::SubterraneanSettlement) ? -3.2f : -2.8f);
        const float off_z = (plan.archetype == ChunkArchetype::SubterraneanSettlement) ? -4.2f : -2.4f;
        float nx_l = plan.hub_lx + off_x;
        float nz_l = plan.hub_lz + off_z;
        float ny_l = eval_chamber_floor_ly(plan, nx_l, nz_l);
        if (plan.has_water && ny_l < plan.water_ly - 0.1f) {
            nx_l = plan.hub_lx + 6.4f;
            nz_l = plan.hub_lz + 5.2f;
            ny_l = std::max(eval_chamber_floor_ly(plan, nx_l, nz_l), plan.water_ly - 0.15f);
        }
        if (plan.portal_down) {
            const float sdx = nx_l - plan.down_shaft_lx, sdz = nz_l - plan.down_shaft_lz;
            const float sd = det_hypot_f(sdx, sdz);
            if (sd < plan.down_shaft_r + 1.8f) {
                const float ux = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                const float uz = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                nx_l = plan.down_shaft_lx + ux * (plan.down_shaft_r + 2.0f);
                nz_l = plan.down_shaft_lz + uz * (plan.down_shaft_r + 2.0f);
            }
        }
        for (const auto& col : plan.prop_colliders) {
            if (col.climbable) continue;
            const Vec3Mm q_rel{static_cast<std::int64_t>(std::llround(static_cast<double>(nx_l) * 1000.0)),
                               static_cast<std::int64_t>(std::llround(static_cast<double>(ny_l + 0.72f) * 1000.0)),
                               static_cast<std::int64_t>(std::llround(static_cast<double>(nz_l) * 1000.0))};
            const float dc = static_cast<float>(eval_collider_mm_d(col, q_rel) * 0.001);
            if (dc < 0.65f) {
                const float dx = nx_l - static_cast<float>(col.local_mm.x) * 0.001f;
                const float dz = nz_l - static_cast<float>(col.local_mm.z) * 0.001f;
                const float dl = det_hypot_f(dx, dz);
                nx_l += ((dl > 1e-3f) ? (dx / dl) : 1.0f) * (0.70f - dc);
                nz_l += ((dl > 1e-3f) ? (dz / dl) : 0.0f) * (0.70f - dc);
            }
        }
        ny_l = eval_chamber_floor_ly(plan, nx_l, nz_l);
        npc.pos_mm = npc.base_mm = chunk_local_f_to_mm(c, nx_l, ny_l, nz_l);
        npc.yaw = keyed_unit(world_key_, macro_shift_, c.x, c.y, c.z, 702u) * 2.0f * kPiF;
        inhabitants.push_back(npc);

        // NPC Surveyors leave deterministic mineral chalk blazes on nearby solid prop surfaces in Dcal (§12.3, AP3-A8).
        // Never float mid-air blazes or invoke locking SDF queries while holding cache_mtx_.
        {
            const float blaze_y = ny_l + 1.25f;
            float best_d = 3.0f;
            bool found_wall = false;
            float bx = 0.0f, bz = 0.0f, bnx = 0.0f, bnz = 1.0f;
            for (const auto& col : plan.prop_colliders) {
                if (col.climbable || col.is_gate) continue;
                const float cy = static_cast<float>(col.local_mm.y) * 0.001f;
                const float hy = static_cast<float>(col.half_extents_mm.y) * 0.001f;
                if (blaze_y < cy - hy + 0.10f || blaze_y > cy + hy - 0.10f) continue;
                const float cx = static_cast<float>(col.local_mm.x) * 0.001f;
                const float cz = static_cast<float>(col.local_mm.z) * 0.001f;
                const float dx = nx_l - cx;
                const float dz = nz_l - cz;
                const float d = det_hypot_f(dx, dz);
                if (d < 0.05f || d >= best_d) continue;
                best_d = d;
                if (col.shape == ColliderShape::Box) {
                    const float hx = static_cast<float>(col.half_extents_mm.x) * 0.001f;
                    const float hz = static_cast<float>(col.half_extents_mm.z) * 0.001f;
                    if (std::fabs(dx) * hz >= std::fabs(dz) * hx) {
                        bnx = (dx >= 0.0f) ? 1.0f : -1.0f;
                        bnz = 0.0f;
                        bx = cx + bnx * (hx + 0.05f);
                        bz = std::clamp(nz_l, cz - std::max(0.0f, hz - 0.12f), cz + std::max(0.0f, hz - 0.12f));
                    } else {
                        bnx = 0.0f;
                        bnz = (dz >= 0.0f) ? 1.0f : -1.0f;
                        bx = std::clamp(nx_l, cx - std::max(0.0f, hx - 0.12f), cx + std::max(0.0f, hx - 0.12f));
                        bz = cz + bnz * (hz + 0.05f);
                    }
                } else {
                    const float rad = static_cast<float>(col.half_extents_mm.x) * 0.001f;
                    bnx = dx / d;
                    bnz = dz / d;
                    bx = cx + bnx * (rad + 0.05f);
                    bz = cz + bnz * (rad + 0.05f);
                }
                found_wall = true;
            }
            if (found_wall) {
                const std::uint8_t npc_sym =
                    plan.gas_hazard ? 1u : (plan.has_water ? 2u : (npc.subtype == 0u ? 4u : 0u));
                chalk_blazes_.push_back(ChalkBlazeMark{c, bx, blaze_y, bz, bnx, 0.0f, bnz, npc_sym,
                                                       chalk_blaze_symbol_name(npc_sym), false, 0u});
            }
        }
    }

    // 2. Diverse 12-Species Troglomorphic Fauna & Bioluminescent Harvestable Flora (§11.2)
    // An animal without room where it would swim or hang goes to the nearest place in its own room that has some. If
    // there is none within 4 m it is left out. The rooms around may have no plan yet; all they do is take rock away.
    const auto find_room = [&](WorldInteractiveEntity& e) {
        constexpr std::int64_t kBelowSurfaceMm = 200; // As in step_living_entities
        constexpr double kRoomMm = 220.0;
        ScopedDeterministicFp fp;
        std::array<std::shared_ptr<const ChunkPlan>, 27> own{};
        own[13] = planned;
        const std::int64_t water_mm = std::llround(static_cast<double>(plan.water_ly) * 1000.0);
        const auto place = nearest_room_mm(e.base_mm, [&](Vec3Mm at) {
            const Vec3Mm in{at.x - c.x * kChunkExtentMm, at.y - c.y * kChunkExtentMm, at.z - c.z * kChunkExtentMm};
            if (std::min({in.x, in.y, in.z}) < 0 || std::max({in.x, in.y, in.z}) >= kChunkExtentMm) return false;
            if (plan.has_water && in.y > water_mm - kBelowSurfaceMm) return false; // No bats live over water.
            return ChunkEvalAccelerator::eval_plans_mm_d(world_key_, plan.macro_shift, at, own) >= kRoomMm &&
                   std::ranges::none_of(plan.prop_colliders, [&](const SolidColliderMm& s) {
                       return !s.climbable && eval_collider_mm_d(s, in) < kRoomMm;
                   });
        });
        e.active = place.has_value();
        if (place) e.pos_mm = e.base_mm = *place;
    };
    if (plan.has_water) {
        for (std::uint32_t fi = 0; fi < 4u; ++fi) {
            WorldInteractiveEntity aq{};
            aq.id = numbered_id(0xB000ull, fi, id_base + 10u + fi);
            aq.home_chunk = c;
            aq.kind = InteractiveKind::FaunaCreature;
            aq.subtype = (fi < 3u) ? 0u : 1u;
            aq.name = (aq.subtype == 0u) ? "Eyeless Cavefish (Amblyopsidae)" : "Blind Olm Cave Salamander";
            aq.speech_or_lore =
                "Lateral-line & electroreceptive organs sense water pressure ripples in pitch blackness.";
            const float ang = static_cast<float>(fi) * 1.57f;
            float aq_x = plan.hub_lx + det_cos_f(ang) * 2.8f;
            float aq_z = plan.hub_lz + det_sin_f(ang) * 2.5f;
            if (plan.portal_down) {
                const float sdx = aq_x - plan.down_shaft_lx, sdz = aq_z - plan.down_shaft_lz;
                const float sd = det_hypot_f(sdx, sdz);
                if (sd < plan.down_shaft_r + 1.8f) {
                    const float ux_s = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                    const float uz_s = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                    aq_x = plan.down_shaft_lx + ux_s * (plan.down_shaft_r + 2.2f);
                    aq_z = plan.down_shaft_lz + uz_s * (plan.down_shaft_r + 2.2f);
                }
            }
            const float aq_y = plan.water_ly - ((aq.subtype == 0u) ? 0.34f : 0.22f);
            aq.pos_mm = aq.base_mm = chunk_local_f_to_mm(c, aq_x, aq_y, aq_z);
            aq.radius_mm = 350;
            aq.half_h_mm = 240;
            find_room(aq);
            inhabitants.push_back(aq);
        }
        for (std::uint32_t iso_i = 0; iso_i < 2u; ++iso_i) {
            WorldInteractiveEntity iso{};
            iso.id = numbered_id(0xB080ull, iso_i, id_base + 16u + iso_i);
            iso.home_chunk = c;
            iso.kind = InteractiveKind::FaunaCreature;
            iso.subtype = 2u;
            iso.name = "Giant Troglomorphic Cave Isopod";
            iso.speech_or_lore = "7-plate depigmented amphibious detritivore grazing wet calcite gours.";
            const float ix = plan.hub_lx + (iso_i == 0 ? 5.6f : -5.8f);
            const float iz = plan.hub_lz + (iso_i == 0 ? -3.4f : 3.8f);
            const float iy = std::max(eval_chamber_floor_ly(plan, ix, iz), plan.water_ly - 0.12f);
            iso.pos_mm = iso.base_mm = chunk_local_f_to_mm(c, ix, iy, iz);
            iso.radius_mm = 420;
            iso.half_h_mm = 250;
            inhabitants.push_back(iso);
        }
    } else {
        for (std::uint32_t bi = 0; bi < 3u; ++bi) {
            WorldInteractiveEntity bat{};
            bat.id = numbered_id(0xB100ull, bi, id_base + 20u + bi);
            bat.home_chunk = c;
            bat.kind = InteractiveKind::FaunaCreature;
            bat.subtype = 4u;
            bat.name = "Echolocating Vault Bat";
            bat.speech_or_lore = "Navigates high cavern domes via downward-sweeping FM biosonar click trains.";
            const float ang = static_cast<float>(bi) * 2.094f;
            const float bx = plan.hub_lx + det_cos_f(ang) * 3.4f;
            const float bz = plan.hub_lz + det_sin_f(ang) * 3.1f;
            const float by = plan.floor_ly + 4.3f + 0.35f * static_cast<float>(bi % 2u);
            bat.pos_mm = bat.base_mm = chunk_local_f_to_mm(c, bx, by, bz);
            bat.radius_mm = 360;
            bat.half_h_mm = 240;
            find_room(bat);
            inhabitants.push_back(bat);
        }
        for (std::uint32_t ci = 0; ci < 2u; ++ci) {
            WorldInteractiveEntity crit{};
            crit.id = numbered_id(0xB180ull, ci, id_base + 25u + ci);
            crit.home_chunk = c;
            crit.kind = InteractiveKind::FaunaCreature;
            crit.subtype = 3u;
            crit.name = "Troglomorphic Cave Cricket";
            crit.speech_or_lore = "Rhythmic stridulation falls dead silent whenever an Echo Stalker hunts nearby!";
            const float cx_l = plan.hub_lx + (ci == 0 ? -4.8f : 4.9f);
            const float cz_l = plan.hub_lz + (ci == 0 ? 3.2f : -4.6f);
            const float cy_l = eval_chamber_floor_ly(plan, cx_l, cz_l);
            crit.pos_mm = crit.base_mm = chunk_local_f_to_mm(c, cx_l, cy_l, cz_l);
            crit.radius_mm = 320;
            crit.half_h_mm = 250;
            inhabitants.push_back(crit);
        }
    }

    // Harvestable Bioluminescent Glow-Fungus Grove in every chunk
    {
        WorldInteractiveEntity flora{};
        flora.id = StableId{0xE000ull, id_base + 70u};
        flora.home_chunk = c;
        flora.kind = InteractiveKind::HarvestableFlora;
        flora.subtype = (plan.archetype == ChunkArchetype::AbyssalVentChamber) ? 2u : 0u;
        flora.name =
            (flora.subtype == 2u) ? "Crimson Chemosynthetic Vent Tubeworms" : "Bioluminescent Glow-Fungus Grove";
        flora.speech_or_lore =
            (flora.subtype == 2u)
                ? "Oxidizes abyssal H2S & H2 with zero solar input (+15 HP medicinal extract)."
                : "Saprotrophic cyan-emerald gill-mushrooms; yields lamp-oil lipids & antiseptic poultice (+15 HP).";
        const bool in_dungeon = plan.archetype == ChunkArchetype::AncientDungeon;
        const bool in_settlement = plan.archetype == ChunkArchetype::SubterraneanSettlement;
        const float fx = plan.hub_lx + (in_dungeon ? -5.8f : (in_settlement ? -4.2f : 4.2f));
        const float fz = plan.hub_lz + (in_dungeon ? -4.6f : (in_settlement ? 5.2f : 3.6f));
        const float fy =
            std::max(eval_chamber_floor_ly(plan, fx, fz), plan.has_water ? (plan.water_ly - 0.05f) : -10000.0f);
        flora.pos_mm = flora.base_mm = chunk_local_f_to_mm(c, fx, fy, fz);
        flora.radius_mm = 550;
        flora.half_h_mm = 450;
        inhabitants.push_back(flora);
    }

    // 3. Hostile Subterranean Predators (§11.2 #12, §11.4, §12.3)
    const bool spawn_stalker = (plan.archetype != ChunkArchetype::SubterraneanSettlement) && !plan.has_water &&
                               keyed_unit(world_key_, macro_shift_, c.x, c.y, c.z, 811u) < 0.42f;
    const bool spawn_lurker = (plan.archetype != ChunkArchetype::SubterraneanSettlement) && !spawn_stalker &&
                              (plan.archetype == ChunkArchetype::DelverMine ||
                               keyed_unit(world_key_, macro_shift_, c.x, c.y, c.z, 812u) < 0.36f);
    if (spawn_stalker || spawn_lurker) {
        WorldInteractiveEntity pred{};
        pred.id = StableId{0xF000ull, id_base + 80u};
        pred.home_chunk = c;
        pred.kind = InteractiveKind::HostilePredator;
        pred.subtype = spawn_stalker ? 0u : 1u;
        pred.name = spawn_stalker ? "Blind Chitinous Echo Stalker" : "Venomous Abyssal Rock-Lurker";
        pred.speech_or_lore = spawn_stalker ? "Blind apex predator (950 kg): hunts strictly by sound & mycelial "
                                              "vibrations! Crouch to sneak or strike with H/LMB!"
                                            : "Photophobic ambush arachnid: dazzled by thrown Magnesium Flares (G); "
                                              "strike with Survey Hammer (H/LMB)!";
        pred.hp = pred.max_hp = spawn_stalker ? 105.0f : 75.0f;
        float px_l = plan.hub_lx + (spawn_stalker ? -1.6f : 4.5f);
        float pz_l = plan.hub_lz + (spawn_stalker ? -1.4f : 4.2f);
        if (c.x == 0 && c.y == 0 && c.z == 0 && det_hypot_f(px_l - plan.hub_lx, pz_l - plan.hub_lz) < 8.0f) {
            px_l = plan.hub_lx + 8.5f;
            pz_l = plan.hub_lz + 2.5f;
        }
        float py_l =
            std::max(eval_chamber_floor_ly(plan, px_l, pz_l), plan.has_water ? (plan.water_ly + 0.05f) : -10000.0f);
        if (plan.portal_down) {
            const float sdx = px_l - plan.down_shaft_lx, sdz = pz_l - plan.down_shaft_lz;
            const float sd = det_hypot_f(sdx, sdz);
            if (sd < plan.down_shaft_r + 1.9f) {
                const float ux = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                const float uz = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                px_l = plan.down_shaft_lx + ux * (plan.down_shaft_r + 2.1f);
                pz_l = plan.down_shaft_lz + uz * (plan.down_shaft_r + 2.1f);
            }
        }
        for (const auto& col : plan.prop_colliders) {
            if (col.climbable) continue;
            const Vec3Mm q_rel{static_cast<std::int64_t>(std::llround(static_cast<double>(px_l) * 1000.0)),
                               static_cast<std::int64_t>(std::llround(static_cast<double>(py_l + 0.72f) * 1000.0)),
                               static_cast<std::int64_t>(std::llround(static_cast<double>(pz_l) * 1000.0))};
            const float dc = static_cast<float>(eval_collider_mm_d(col, q_rel) * 0.001);
            if (dc < 0.78f) {
                const float dx = px_l - static_cast<float>(col.local_mm.x) * 0.001f;
                const float dz = pz_l - static_cast<float>(col.local_mm.z) * 0.001f;
                const float dl = det_hypot_f(dx, dz);
                px_l += ((dl > 1e-3f) ? (dx / dl) : 1.0f) * (0.85f - dc);
                pz_l += ((dl > 1e-3f) ? (dz / dl) : 0.0f) * (0.85f - dc);
            }
        }
        py_l = std::max(eval_chamber_floor_ly(plan, px_l, pz_l), plan.has_water ? (plan.water_ly + 0.05f) : -10000.0f);
        pred.pos_mm = pred.base_mm = chunk_local_f_to_mm(c, px_l, py_l, pz_l);
        pred.radius_mm = 680;
        pred.half_h_mm = 720;
        inhabitants.push_back(pred);
    }

    // 4. Archetype-Specific Interactive Mechanisms, Secret-Vault Treasures & Collectibles (§10, §11.4)
    if (plan.archetype == ChunkArchetype::AncientDungeon) {
        auto in_world = [&](Vec3Mm at) -> Vec3Mm {
            return {c.x * kChunkExtentMm + at.x, c.y * kChunkExtentMm + at.y, c.z * kChunkExtentMm + at.z};
        };
        if (plan.has_portcullis_gate) {
            WorldInteractiveEntity lev{};
            lev.home_chunk = c;
            lev.kind = InteractiveKind::PortcullisLever;
            lev.name = "Counterweight Portcullis Lever";
            lev.speech_or_lore = "Raises or lowers the forged-iron sanctum portcullis.";
            for (std::size_t side = 0; side < plan.gate_levers_mm.size(); ++side) { // One on each side of the gate
                lev.id = StableId{(side == 0u) ? kSouthLeverIds : kNorthLeverIds, id_base + 30u};
                lev.pos_mm = lev.base_mm = in_world(plan.gate_levers_mm[side]);
                inhabitants.push_back(lev);
            }
        }
        WorldInteractiveEntity item{};
        item.id = numbered_id(0xD000ull, 0u, id_base + 40u);
        item.home_chunk = c;
        const bool is_map_cache = (keyed_u24(world_key_, macro_shift_, c.x, c.y, c.z, 831u) % 2u) == 0u;
        item.kind = is_map_cache ? InteractiveKind::CollectibleMap : InteractiveKind::CollectibleArtifact;
        item.name = is_map_cache ? "Surveyor's Parchment Map (Kappa)" : "Votive Sunless Medallion (Theta)";
        item.speech_or_lore =
            is_map_cache ? "Hand-drawn Delver chart showing nearby shafts, secret hollow walls & rumored mine veins."
                         : "Forged in Year 84 of Khar-Dum; single-custodian provenance verified.";
        item.pos_mm = item.base_mm =
            chunk_local_f_to_mm(c, plan.hub_lx + 3.4f, plan.floor_ly + 0.52f, plan.hub_lz - 3.2f);
        item.radius_mm = 350;
        item.half_h_mm = 300;
        inhabitants.push_back(item);

        if (plan.has_secret_vault) {
            WorldInteractiveEntity relic{};
            relic.id = StableId{0xD080ull, id_base + 45u};
            relic.home_chunk = c;
            relic.kind = InteractiveKind::CollectibleArtifact;
            relic.name = "Sealed Crown of the Deep Wardens (Secret Vault Theta)";
            relic.speech_or_lore = "Concealed behind a 0.85 m hollow ashlar wall since the Third Siege!";
            relic.pos_mm = relic.base_mm =
                chunk_local_f_to_mm(c, plan.secret_vault_lx, plan.floor_ly + 0.35f, plan.secret_vault_lz);
            relic.radius_mm = 420;
            relic.half_h_mm = 350;
            inhabitants.push_back(relic);
        }

        // Spawn LockKeyPlan mechanisms (CounterweightLever, KeyRingEmblem, HydraulicSluiceWheel) in their planned
        // placed_in_room / sluice_wheel_room (§10.2, AP3-D1), where place_lock_plan_mm found a free place
        if (plan.has_dungeon_plan) {
            for (std::size_t li = 0; li < plan.lock_things_mm.size(); ++li) {
                const auto& lkp = plan.dungeon_plan.lock_plan.placements[li];
                const Vec3Mm at = plan.lock_things_mm[li];
                if (lkp.mechanism == generation::constructed::GateMechanismKind::KeyRingEmblem) {
                    WorldInteractiveEntity emb{};
                    emb.id = numbered_id(kEmblemIds, static_cast<std::uint32_t>(li), id_base + 46u + li);
                    emb.home_chunk = c;
                    emb.kind = InteractiveKind::CollectibleArtifact;
                    emb.subtype = lkp.gate_bit;
                    emb.name = "Warden Gate Key-Ring Emblem (Bit " + std::to_string(lkp.gate_bit) + ")";
                    emb.speech_or_lore =
                        "Non-consumable lock-and-key emblem placed in room " + std::to_string(lkp.placed_in_room) + ".";
                    emb.pos_mm = emb.base_mm = in_world(Vec3Mm{at.x, at.y + 420LL, at.z});
                    emb.radius_mm = 350;
                    emb.half_h_mm = 300;
                    inhabitants.push_back(emb);
                } else if (lkp.mechanism == generation::constructed::GateMechanismKind::CounterweightLever) {
                    WorldInteractiveEntity lev{};
                    lev.id = numbered_id(0xC0C0ull, static_cast<std::uint32_t>(li), id_base + 60u + li);
                    lev.home_chunk = c;
                    lev.kind = InteractiveKind::PortcullisLever;
                    lev.subtype = lkp.gate_bit;
                    lev.name = "Counterweight Gate Lever (Bit " + std::to_string(lkp.gate_bit) + ")";
                    lev.speech_or_lore =
                        "Non-consumable counterweight lever placed in room " + std::to_string(lkp.placed_in_room) + ".";
                    lev.pos_mm = lev.base_mm = in_world(at);
                    inhabitants.push_back(lev);
                }
            }
            if (plan.dungeon_plan.lock_plan.has_water_puzzle) {
                WorldInteractiveEntity sw{};
                sw.id = StableId{0xC0D0ull, id_base + 70u};
                sw.home_chunk = c;
                sw.kind = InteractiveKind::SluiceWheel;
                sw.name = "Dungeon Hydraulic Sluice Capstan";
                sw.speech_or_lore = "Reversible sluice wheel draining flooded dungeon cut edge in room " +
                                    std::to_string(plan.dungeon_plan.lock_plan.sluice_wheel_room) + ".";
                sw.pos_mm = sw.base_mm = in_world(plan.sluice_wheel_mm);
                inhabitants.push_back(sw);
            }
        }

        if (keyed_u24(world_key_, macro_shift_, c.x, c.y, c.z, 835u) % 3u != 0u) {
            // Spawn primary hub fair trap (floor_ly) + planned room fair traps at planned coordinates (§10.2, AP3-A7)
            WorldInteractiveEntity trap{};
            trap.id = numbered_id(0xC300ull, 0u, id_base + 48u);
            trap.home_chunk = c;
            trap.kind = InteractiveKind::PressureTrap;
            trap.subtype = 0u; // Protruding 35 mm plate
            trap.name = "Bronze-Rimmed Stone Pressure Plate Trap";
            trap.speech_or_lore =
                "Protrudes 35 mm above ashlar paving; crouch (C) to cross safely or press E to wedge with a piton!";
            trap.pos_mm = trap.base_mm = chunk_local_f_to_mm(c, plan.hub_lx - 2.8f, plan.floor_ly, plan.hub_lz + 3.6f);
            trap.radius_mm = 680;
            trap.half_h_mm = 250;
            inhabitants.push_back(trap);

            std::uint32_t extra_traps = 0u;
            for (const auto& rm : plan.dungeon_plan.rooms) {
                if (!rm.has_fair_trap || extra_traps >= plan.room_traps_mm.size()) continue;
                std::uint8_t st_trap = 0u;
                if (rm.trap_telegraph == "visible_dart_embrasure")
                    st_trap = 1u;
                else if (rm.trap_telegraph == "audible_tripwire")
                    st_trap = 2u;
                WorldInteractiveEntity tr2{};
                tr2.id = numbered_id(0xC300ull, 1u + extra_traps, id_base + 148u + extra_traps);
                tr2.home_chunk = c;
                tr2.kind = InteractiveKind::PressureTrap;
                tr2.subtype = st_trap;
                tr2.name = (st_trap == 0u) ? "Bronze-Rimmed 35mm Pressure Plate Trap"
                                           : ((st_trap == 1u) ? "Visible Bronze Wall Dart Embrasure Trap"
                                                              : "Audible Taut Tripwire Snare Trap");
                tr2.speech_or_lore = std::string(world::culture_profile(rm.trap_builder_culture).name) + " (age " +
                                     std::to_string(rm.trap_age_years) +
                                     " yr): 35 mm bronze telegraph; crouch or disarm with good.climb_piton (E)!";
                tr2.pos_mm = tr2.base_mm = in_world(plan.room_traps_mm[extra_traps]);
                tr2.radius_mm = 620;
                tr2.half_h_mm = 280;
                inhabitants.push_back(tr2);
                ++extra_traps;
            }
        }
    } else if (plan.archetype == ChunkArchetype::DelverMine) {
        float rail_lx = plan.hub_lx;
        if (plan.portal_down && std::fabs(rail_lx - plan.down_shaft_lx) < plan.down_shaft_r + 1.4f) {
            rail_lx = plan.down_shaft_lx +
                      ((plan.hub_lx >= plan.down_shaft_lx) ? (plan.down_shaft_r + 1.5f) : -(plan.down_shaft_r + 1.5f));
        }
        const bool as_drawn = generator() >= config::WorldGenerator::V370;
        if (as_drawn) rail_lx = mine_rail_x(plan);
        if (as_drawn ? stands(plan, kMineRails) : (!plan.has_mine_plan || plan.mine_plan_v3.base.has_minecart_rails)) {
            WorldInteractiveEntity cart{};
            cart.id = StableId{0xC100ull, id_base + 50u};
            cart.home_chunk = c;
            cart.kind = InteractiveKind::Minecart;
            cart.name = "Riveted Ore Minecart";
            cart.speech_or_lore = "Rolls along the graded iron haulage rails on conserved momentum.";
            cart.pos_mm = cart.base_mm = chunk_local_f_to_mm(c, rail_lx, plan.floor_ly + 0.42f, plan.hub_lz - 1.8f);
            cart.rail_min_mm =
                c.z * kChunkExtentMm +
                static_cast<std::int64_t>(std::llround(static_cast<double>(plan.hub_lz - 5.2f) * 1000.0));
            cart.rail_max_mm =
                c.z * kChunkExtentMm +
                static_cast<std::int64_t>(std::llround(static_cast<double>(plan.hub_lz + 5.2f) * 1000.0));
            if (as_drawn) {
                const MineLane& lane = plan.mine_lanes[0];
                const float z0 = lane.z0 + 0.8f, z1 = lane.z1 - 0.8f;
                cart.pos_mm = cart.base_mm =
                    chunk_local_f_to_mm(c, rail_lx, lane.floor_ly + 0.285f, std::clamp(plan.hub_lz - 1.8f, z0, z1));
                cart.rail_min_mm = chunk_local_f_to_mm(c, 0.0f, 0.0f, z0).z;
                cart.rail_max_mm = chunk_local_f_to_mm(c, 0.0f, 0.0f, z1).z;
            }
            cart.radius_mm = 720;
            cart.half_h_mm = 550;
            inhabitants.push_back(cart);
        }

        // Per-ore mineral assemblage drives collectible cobble name (§5.3.1, AP3-A9)
        const std::string assemblage_name = (plan.geo.ore.present && plan.geo.ore.assemblage != "none")
                                                ? (std::string(plan.geo.ore.assemblage) + " Ore Cobble (3.0 kg)")
                                                : std::string("Au-Ag-Quartz-Chalcopyrite Ore Cobble (3.0 kg)");
        WorldInteractiveEntity ore{};
        ore.id = numbered_id(0xD100ull, 0u, id_base + 51u);
        ore.home_chunk = c;
        ore.kind = InteractiveKind::CollectibleOre;
        ore.name = assemblage_name;
        ore.speech_or_lore = plan.geo.ore.present ? ("Causal ore deposit: " + std::string(plan.geo.ore.logical_id) +
                                                     " (" + std::to_string(plan.geo.ore.grade_ppm) + " ppm).")
                                                  : std::string("High-grade hydrothermal vein specimen.");
        ore.pos_mm = ore.base_mm =
            chunk_local_f_to_mm(c, plan.hub_lx - 2.4f, plan.floor_ly + 0.16f, plan.hub_lz + 1.6f);
        ore.radius_mm = 320;
        inhabitants.push_back(ore);

        // Abandoned mine archaeology: discarded tools & secondary ore pile (§10.3, AP3-A6, AP3-D2)
        if (plan.has_mine_plan && plan.mine_plan_v3.base.abandoned && plan.mine_plan_v3.base.has_abandoned_remains) {
            WorldInteractiveEntity tool_rem{};
            tool_rem.id = StableId{0xD180ull, id_base + 52u};
            tool_rem.home_chunk = c;
            tool_rem.kind = InteractiveKind::CollectibleOil;
            tool_rem.name = "Abandoned Delver Lamp & Survey Kit";
            tool_rem.speech_or_lore =
                "Left behind when this mine was abandoned (" + plan.mine_plan_v3.base.abandonment_reason + ").";
            tool_rem.pos_mm = tool_rem.base_mm =
                chunk_local_f_to_mm(c, plan.hub_lx + 2.6f, plan.floor_ly + 0.18f, plan.hub_lz + 2.2f);
            tool_rem.radius_mm = 340;
            inhabitants.push_back(tool_rem);

            WorldInteractiveEntity ore_pile{};
            ore_pile.id = StableId{0xD190ull, id_base + 53u};
            ore_pile.home_chunk = c;
            ore_pile.kind = InteractiveKind::CollectibleOre;
            ore_pile.name = "Abandoned Ore Pile (" + assemblage_name + ")";
            ore_pile.speech_or_lore =
                "Stacked near the drift collar before abandonment (" + plan.mine_plan_v3.base.abandonment_reason + ").";
            ore_pile.pos_mm = ore_pile.base_mm =
                chunk_local_f_to_mm(c, plan.hub_lx - 2.9f, plan.floor_ly + 0.18f, plan.hub_lz - 2.4f);
            ore_pile.radius_mm = 380;
            inhabitants.push_back(ore_pile);
        }

        if (plan.portal_down && (!plan.has_mine_plan || plan.mine_plan_v3.base.has_counterweight_hoist)) {
            WorldInteractiveEntity hoist{};
            hoist.id = StableId{0xC400ull, id_base + 55u};
            hoist.home_chunk = c;
            hoist.kind = InteractiveKind::HoistLift;
            hoist.name = "Counterweight Forged-Iron Hoist Cage Lift";
            hoist.speech_or_lore = "Carries miners & ore crates smoothly across the 32.8 m vertical hoist shaft!";
            hoist.pos_mm = hoist.base_mm =
                chunk_local_f_to_mm(c, plan.down_shaft_lx, plan.floor_ly, plan.down_shaft_lz);
            hoist.rail_max_mm = hoist.pos_mm.y;
            hoist.rail_min_mm = hoist.pos_mm.y - kChunkExtentMm;
            hoist.radius_mm = 1080;
            hoist.half_h_mm = 1200;
            inhabitants.push_back(hoist);
        }
    } else if (plan.archetype == ChunkArchetype::SubterraneanSettlement) {
        WorldInteractiveEntity smith{};
        smith.id = StableId{0xA080ull, id_base + 61u};
        smith.home_chunk = c;
        smith.kind = InteractiveKind::NpcExplorer;
        smith.subtype = 0u;
        smith.name = "Hydraulic Forge-Wright Torin";
        smith.speech_or_lore = "The undershot cavern wheel turns day and night on subterranean river head, driving our "
                               "iron trip-hammer without burning scarce timber!";
        if (generator() >= config::WorldGenerator::V370) smith.speech_or_lore = smith_words(plan);
        smith.pos_mm = smith.base_mm = chunk_local_f_to_mm(c, plan.hub_lx + 3.4f, plan.floor_ly, plan.hub_lz + 4.0f);
        smith.yaw = -1.2f;
        inhabitants.push_back(smith);

        if (!plan.has_settlement || plan.city_plan_v3.hydraulics.has_sluice_gate) {
            WorldInteractiveEntity sluice{};
            sluice.id = numbered_id(0xC200ull, 0u, id_base + 62u);
            sluice.home_chunk = c;
            sluice.kind = InteractiveKind::SluiceWheel;
            sluice.name = "Settlement Mill-Race & Siphon Sluice Capstan";
            sluice.speech_or_lore =
                "Regulates river weir head feeding the Undershot Waterwheel and Inverted-U Cistern Siphon.";
            sluice.pos_mm = sluice.base_mm =
                chunk_local_f_to_mm(c, plan.hub_lx + 3.6f, plan.floor_ly, plan.hub_lz - 4.2f);
            sluice.radius_mm = 450;
            sluice.half_h_mm = 650;
            inhabitants.push_back(sluice);
        }

        WorldInteractiveEntity ingot{};
        ingot.id = numbered_id(0xD100ull, 1u, id_base + 63u);
        ingot.home_chunk = c;
        ingot.kind = InteractiveKind::CollectibleOre;
        ingot.name = "Water-Hammered Sulfide Iron Billet (3.0 kg)";
        ingot.speech_or_lore = "Stamped beneath the waterwheel trip-hammer of Khar-Vael Hold.";
        ingot.pos_mm = ingot.base_mm =
            chunk_local_f_to_mm(c, plan.hub_lx + 4.4f, plan.floor_ly + 0.32f, plan.hub_lz + 3.4f);
        ingot.radius_mm = 320;
        inhabitants.push_back(ingot);

        WorldInteractiveEntity chart{};
        chart.id = numbered_id(0xD000ull, 1u, id_base + 64u);
        chart.home_chunk = c;
        chart.kind = InteractiveKind::CollectibleMap;
        chart.name = "Hold Charter & Hydraulic Survey Roll (Kappa)";
        chart.speech_or_lore = "Records the parabolic river bridge, cistern siphon, and trade drifts of the Hold.";
        chart.pos_mm = chart.base_mm =
            chunk_local_f_to_mm(c, plan.hub_lx - 4.2f, plan.floor_ly + 0.36f, plan.hub_lz - 5.2f);
        chart.radius_mm = 350;
        inhabitants.push_back(chart);
    } else if (plan.has_water) {
        WorldInteractiveEntity sluice{};
        sluice.id = numbered_id(0xC200ull, 1u, id_base + 60u);
        sluice.home_chunk = c;
        sluice.kind = InteractiveKind::SluiceWheel;
        sluice.name = "Cast-Iron Hydraulic Sluice Capstan";
        sluice.speech_or_lore = "Regulates local grotto weir head (+/- 0.45 m conserved water level).";
        const float sx_l = plan.hub_lx - 5.4f;
        const float sz_l = plan.hub_lz - 4.8f;
        const float sy_l = std::max(eval_chamber_floor_ly(plan, sx_l, sz_l), plan.water_ly + 0.05f);
        sluice.pos_mm = sluice.base_mm = chunk_local_f_to_mm(c, sx_l, sy_l, sz_l);
        sluice.radius_mm = 450;
        sluice.half_h_mm = 650;
        inhabitants.push_back(sluice);
    }

    // What drawn_thing_mm_d() knows reaches as far as this.
    for (std::size_t ei = first_new_entity; generator() >= config::WorldGenerator::V370 && ei < inhabitants.size();
         ++ei) {
        auto& e = inhabitants[ei];
        if (e.kind == InteractiveKind::SluiceWheel) {
            e.radius_mm = 500;
            e.half_h_mm = 670;
        } else if (e.kind == InteractiveKind::Minecart) {
            e.radius_mm = 790;
            e.half_h_mm = 610;
        }
    }

    // In a settlement of 3.7.0 and later nobody and nothing stands in a wall: it goes to the next free floor or plinth.
    const bool on_free_ground =
        generator() >= config::WorldGenerator::V370 && plan.archetype == ChunkArchetype::SubterraneanSettlement;
    for (std::size_t ei = first_new_entity; on_free_ground && ei < inhabitants.size(); ++ei) {
        auto& e = inhabitants[ei];
        const bool person = e.kind == InteractiveKind::NpcExplorer;
        if (!(e.home_chunk == c) || !(person || lies_in_place(e.kind))) continue;
        const Vec3Mm in{e.pos_mm.x - c.x * kChunkExtentMm, 0LL, e.pos_mm.z - c.z * kChunkExtentMm};
        const auto at =
            free_place_mm(plan, in, person ? 450LL : ((e.kind == InteractiveKind::SluiceWheel) ? 520LL : 300LL));
        if (!at) continue;
        // What lay on the plinth of a building that has none here lies on the floor.
        const std::int64_t floor_mm = std::llround(static_cast<double>(plan.floor_ly) * 1000.0);
        const std::int64_t above = std::min<std::int64_t>(e.pos_mm.y - c.y * kChunkExtentMm - floor_mm, 60LL);
        e.pos_mm = e.base_mm =
            Vec3Mm{c.x * kChunkExtentMm + at->x, c.y * kChunkExtentMm + at->y + above, c.z * kChunkExtentMm + at->z};
    }

    // Whether another thing that is taken or used where it lies is so near to a place that one reaches both
    const auto beside_another = [&](const WorldInteractiveEntity& e, Vec3Mm place) {
        return std::any_of(inhabitants.begin() + static_cast<std::ptrdiff_t>(first_new_entity), inhabitants.end(),
                           [&](const auto& o) {
                               const std::int64_t dx = o.pos_mm.x - place.x, dz = o.pos_mm.z - place.z;
                               return &o != &e &&
                                      (lies_in_place(o.kind) || o.kind == InteractiveKind::HoistLift ||
                                       o.kind == InteractiveKind::PortcullisLever) &&
                                      dx * dx + dz * dz < 1'600LL * 1'600LL;
                           });
    };

    // Nor in the pillar or on the heap that holds the roof.
    for (std::size_t ei = first_new_entity; plan.roof_care != RoofCare::None && ei < inhabitants.size(); ++ei) {
        auto& e = inhabitants[ei];
        const auto at = mm_to_chunk_local_f(e.base_mm, c);
        if (!(e.home_chunk == c) || e.kind == InteractiveKind::Minecart || at[1] > plan.floor_ly + 2.5f) continue;
        const auto taken = [&](float x, float z) {
            return lies_in_place(e.kind) && beside_another(e, chunk_local_f_to_mm(c, x, at[1], z));
        };
        const auto free = beside_roof_care(plan, at[0], at[2], static_cast<float>(e.radius_mm) * 0.001f, taken);
        if (free[0] == at[0] && free[1] == at[2]) continue;
        e.pos_mm = e.base_mm = chunk_local_f_to_mm(c, free[0], at[1], free[1]);
    }

    // 5. Authoritative Millimetre Rigid-Body & XPBD Tethered Hanging Props (§9.3.2)
    {
        auto safe_alcove = [&](float& px, float& pz) {
            if (plan.portal_down) {
                const float sdx = px - plan.down_shaft_lx, sdz = pz - plan.down_shaft_lz;
                const float sd = det_hypot_f(sdx, sdz);
                if (sd < plan.down_shaft_r + 2.2f) {
                    const float ux = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                    const float uz = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                    px = plan.down_shaft_lx + ux * (plan.down_shaft_r + 2.4f);
                    pz = plan.down_shaft_lz + uz * (plan.down_shaft_r + 2.4f);
                }
            }
        };

        if (plan.archetype == ChunkArchetype::AncientDungeon || plan.archetype == ChunkArchetype::DelverMine ||
            plan.archetype == ChunkArchetype::SubterraneanSettlement) {
            float lx_l = plan.hub_lx - 1.95f;
            float lz_l = plan.hub_lz - 1.35f;
            safe_alcove(lx_l, lz_l);
            const float anchor_ly =
                plan.floor_ly + ((plan.archetype == ChunkArchetype::SubterraneanSettlement) ? 4.65f : 4.25f);
            const std::int32_t chain_len_mm = 1350;
            const Vec3Mm anchor_mm = chunk_local_f_to_mm(c, lx_l, anchor_ly, lz_l);

            LivePhysicsProp lamp{};
            lamp.home_chunk = c;
            lamp.kind = PhysicsPropKind::HangingLantern;
            lamp.lit = true;
            lamp.body.id = deterministic_chunk_prop_id(gcx, gcy, gcz, 0u);
            lamp.body.shape = physics::RigidShapeKind::Sphere;
            lamp.body.half_extents_mm = {180, 180, 180};
            lamp.body.mass_g = 4'800;
            lamp.body.restitution_u16 = 19'660;
            lamp.body.friction_u16 = 26'214;
            lamp.body.cross_section_cm2 = 950;
            lamp.body.pos_mm = Vec3Mm{anchor_mm.x, anchor_mm.y - chain_len_mm, anchor_mm.z};
            lamp.body.prev_pos_mm = lamp.body.pos_mm;
            lamp.has_tether = true;
            lamp.tether.body_a = lamp.body.id;
            lamp.tether.anchor_to_world = true;
            lamp.tether.world_anchor_mm = anchor_mm;
            lamp.tether.rest_length_mm = chain_len_mm;
            lamp.tether.compliance_mm_per_kN = 0;
            lamp.tether.unilateral_rope = true;
            things.push_back(lamp);

            float cx_l = plan.hub_lx - 5.15f;
            float cz_l = plan.hub_lz + ((plan.archetype == ChunkArchetype::SubterraneanSettlement) ? -5.8f : 2.15f);
            safe_alcove(cx_l, cz_l);
            {
                const auto free = beside_roof_care(plan, cx_l, cz_l, 0.5f);
                cx_l = free[0], cz_l = free[1];
            }
            float fl_c =
                std::max(eval_chamber_floor_ly(plan, cx_l, cz_l), plan.has_water ? (plan.water_ly + 0.05f) : -10000.0f);
            if (on_free_ground) {
                if (const auto at = free_place_mm(plan, chunk_local_f_to_mm({}, cx_l, 0.0f, cz_l), 460LL)) {
                    cx_l = static_cast<float>(at->x) * 0.001f;
                    fl_c = static_cast<float>(at->y) * 0.001f;
                    cz_l = static_cast<float>(at->z) * 0.001f;
                }
            }
            for (int st_i = 0; st_i < 2; ++st_i) {
                LivePhysicsProp crate{};
                crate.home_chunk = c;
                crate.kind = PhysicsPropKind::SupplyCrate;
                crate.yaw = 0.18f * static_cast<float>(st_i);
                crate.body.id = deterministic_chunk_prop_id(gcx, gcy, gcz, 1u + static_cast<std::uint32_t>(st_i));
                crate.body.shape = physics::RigidShapeKind::Box;
                crate.body.half_extents_mm = {310, 280, 310};
                crate.body.mass_g = 14'500;
                crate.body.restitution_u16 = 9'830;
                crate.body.friction_u16 = 42'598;
                crate.body.cross_section_cm2 = 3'400;
                const Vec3Mm base_c = chunk_local_f_to_mm(c, cx_l + 0.04f * static_cast<float>(st_i), fl_c, cz_l);
                crate.body.pos_mm =
                    Vec3Mm{base_c.x, base_c.y + 282LL + static_cast<std::int64_t>(st_i) * 564LL, base_c.z};
                crate.body.prev_pos_mm = crate.body.pos_mm;
                things.push_back(crate);
            }
        } else {
            float bx_l = plan.hub_lx + 4.85f;
            float bz_l = plan.hub_lz - 2.65f;
            safe_alcove(bx_l, bz_l);
            {
                const auto free = beside_roof_care(plan, bx_l, bz_l, 0.3f);
                bx_l = free[0], bz_l = free[1];
            }
            const float fl_b = eval_chamber_floor_ly(plan, bx_l, bz_l);
            const Vec3Mm base_b = chunk_local_f_to_mm(c, bx_l, fl_b, bz_l);
            LivePhysicsProp bld{};
            bld.home_chunk = c;
            bld.kind = PhysicsPropKind::SpallBoulder;
            bld.body.id = deterministic_chunk_prop_id(gcx, gcy, gcz, 3u);
            bld.body.shape = physics::RigidShapeKind::Sphere;
            bld.body.half_extents_mm = {290, 290, 290};
            // Real rock density ~2,600 kg/m^3 * (4/3 pi 0.29^3 = 102.16 L) = 265,600 g (sinks in water, 2.14)
            bld.body.mass_g = 265'600;
            bld.body.inertia_g_mm2 = physics::PhysicsWorld::compute_principal_inertia_g_mm2(bld.body);
            bld.body.restitution_u16 = 13'107;
            bld.body.friction_u16 = 39'321;
            bld.body.cross_section_cm2 = 2'600;
            bld.body.pos_mm = Vec3Mm{base_b.x, base_b.y + 310LL, base_b.z};
            bld.body.prev_pos_mm = bld.body.pos_mm;
            things.push_back(bld);
        }
    }

    // Nothing that is taken or used where it lies hangs over the drop shaft: it goes to the floor beside it
    if (plan.portal_down) {
        const std::shared_ptr<const ChunkPlan> self(std::shared_ptr<const ChunkPlan>{}, &plan);
        std::array<std::shared_ptr<const ChunkPlan>, 27> only_this{};
        only_this[13] = self;
        auto is_open = [&](Vec3Mm at) {
            return ChunkEvalAccelerator::eval_plans_mm_d(world_key_, macro_shift_, at, only_this, nullptr, {}, false) >
                   300.0;
        };
        for (std::size_t ei = first_new_entity; ei < inhabitants.size(); ++ei) {
            auto& e = inhabitants[ei];
            if (!(e.home_chunk == c) || !lies_in_place(e.kind)) continue;
            const float x = static_cast<float>(e.pos_mm.x - c.x * kChunkExtentMm) * 0.001f;
            const float z = static_cast<float>(e.pos_mm.z - c.z * kChunkExtentMm) * 0.001f;
            const float off_x = x - plan.down_shaft_lx, off_z = z - plan.down_shaft_lz;
            const float off = det_hypot_f(off_x, off_z);
            if (off >= plan.down_shaft_r) continue;
            const float ux = (off > 1e-3f) ? off_x / off : 1.0f, uz = (off > 1e-3f) ? off_z / off : 0.0f;
            const float above_floor =
                static_cast<float>(e.pos_mm.y - c.y * kChunkExtentMm) * 0.001f - eval_chamber_floor_ly(plan, x, z);
            for (int turn = 0; turn < 12; ++turn) { // Straight away from the shaft, or up to half a turn to each side
                const float angle = static_cast<float>((turn % 2 == 0) ? turn / 2 : -(turn + 1) / 2) * (kPiF / 6.0f);
                const float ca = det_cos_f(angle), sa = det_sin_f(angle);
                const float nx = plan.down_shaft_lx + (ux * ca - uz * sa) * (plan.down_shaft_r + 0.9f);
                const float nz = plan.down_shaft_lz + (ux * sa + uz * ca) * (plan.down_shaft_r + 0.9f);
                const Vec3Mm place = chunk_local_f_to_mm(c, nx, eval_chamber_floor_ly(plan, nx, nz) + above_floor, nz);
                if (beside_another(e, place) || !is_open(Vec3Mm{place.x, place.y + 700LL, place.z})) continue;
                e.pos_mm = e.base_mm = place;
                break;
            }
        }
    }

    population().remember_plan(first_new_entity, first_new_thing);
    // Reconcile newly spawned chunk entities with persisted World::Dcal & World::E state (AP2-D24)
    if (attached_world_ != nullptr) {
        for (std::size_t ei = first_new_entity; ei < inhabitants.size(); ++ei) {
            auto& e = inhabitants[ei];
            if (e.home_chunk == c) restore_saved_state(*attached_world_, e);
        }
    }
    population().come_back(c, first_new_entity, first_new_thing);
    if (attached_world_ != nullptr) {
        const auto open = saved_gate_open_locked(*attached_world_, c);
        if (open && *open != gate_open_locked(c)) set_gate_open_locked(c, *open);
    }
    // The levers stand as their gate does. The plan has them shut, whether the gate was opened before or not.
    for (std::size_t ei = first_new_entity; ei < inhabitants.size(); ++ei) {
        auto& e = inhabitants[ei];
        if (e.kind == InteractiveKind::PortcullisLever) e.toggled = gate_open_locked(c);
    }
}

} // namespace islwe::runtime
