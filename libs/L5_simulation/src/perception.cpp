#include "islwe/simulation/perception.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <tuple>

#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"

namespace islwe::simulation {

namespace {

std::int64_t length_mm(Vec3Mm a, Vec3Mm b) {
    const std::int64_t dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dx * dx + dy * dy + dz * dz)));
}

} // namespace

bool ranks_before(const ObservationEvidence& a, const ObservationEvidence& b) noexcept {
    return std::tie(a.detection_tick.ticks, a.source_id, a.sense) <
           std::tie(b.detection_tick.ticks, b.source_id, b.sense);
}

bool clear_line(Vec3Mm from, Vec3Mm to, const DistanceMmFn& distance_mm, PerceptionWork& work) {
    ++work.lines;
    const std::int64_t len = length_mm(from, to);
    std::int64_t gone = 0;
    for (std::size_t i = 0; i < kMaxLineSamples; ++i) {
        const Vec3Mm at = (len == 0)
                              ? from
                              : Vec3Mm{from.x + (to.x - from.x) * gone / len, from.y + (to.y - from.y) * gone / len,
                                       from.z + (to.z - from.z) * gone / len};
        ++work.distance_samples;
        const std::int64_t room = distance_mm(at);
        if (room <= 0) return false;
        if (gone >= len) return true;
        gone = std::min(len, gone + std::max<std::int64_t>(1, room / 2));
    }
    return false;
}

std::int64_t illuminance_mlx(Vec3Mm at_mm, const std::vector<PointLight>& lights, const DistanceMmFn& distance_mm,
                             PerceptionWork& work) {
    struct Part {
        std::int64_t mlx;
        const PointLight* light;
    };
    std::vector<Part> parts;
    for (const auto& l : lights) {
        const std::int64_t d = std::max<std::int64_t>(300, length_mm(at_mm, l.at_mm));
        if (d > 100'000) continue;
        const std::int64_t mlx = l.millicandela * 1'000'000 / (d * d);
        if (mlx >= 1) parts.push_back({mlx, &l});
    }
    std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) {
        // By place too: lamps of different rooms can have the same id
        return (a.mlx != b.mlx) ? (a.mlx > b.mlx)
                                : (std::tie(a.light->id, a.light->at_mm) < std::tie(b.light->id, b.light->at_mm));
    });
    std::int64_t sum = 0;
    std::size_t lit_by = 0;
    for (std::size_t i = 0; i < std::min(parts.size(), kMaxLightsTried) && lit_by < kMaxLitBy; ++i) {
        const Vec3Mm lamp = parts[i].light->at_mm;
        const std::int64_t d = length_mm(at_mm, lamp);
        const std::int64_t part = std::max<std::int64_t>(0, d - kLampMm);
        const Vec3Mm edge =
            (d == 0) ? at_mm
                     : Vec3Mm{at_mm.x + (lamp.x - at_mm.x) * part / d, at_mm.y + (lamp.y - at_mm.y) * part / d,
                              at_mm.z + (lamp.z - at_mm.z) * part / d};
        if (!clear_line(at_mm, edge, distance_mm, work)) continue;
        sum += parts[i].mlx;
        ++lit_by;
    }
    return sum;
}

std::int64_t sight_range_mm(std::int64_t target_mlx, std::int32_t acuity_mm) noexcept {
    if (target_mlx <= 0) return 0;
    return std::min<std::int64_t>(40'000, static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(target_mlx))) *
                                              acuity_mm);
}

std::optional<ObservationEvidence> perceive_by_sight(const VisionQuery& q, const DistanceMmFn& distance_mm,
                                                     PerceptionWork& work) {
    if (q.blind) return std::nullopt;
    const std::int64_t range = sight_range_mm(q.target_mlx, q.acuity_mm);
    for (const Vec3Mm& at : q.target_mm) {
        const std::int64_t d = length_mm(q.eye_mm, at);
        if (range <= 0 || d > range || !clear_line(q.eye_mm, at, distance_mm, work)) continue;
        return ObservationEvidence{q.now, q.target_id, Sense::Sight,
                                   at,    true,        static_cast<std::int32_t>(65'536 - 32'768 * d / range)};
    }
    return std::nullopt;
}

SoundBandsDb footstep_bands(std::int32_t db) noexcept {
    return {db - 6, db, db - 6, db - 18};
}
SoundBandsDb hammer_bands(std::int32_t db) noexcept {
    return {db - 12, db - 6, db, db - 3};
}

std::int32_t sound_level_ddb(const SoundBandsDb& source, const SoundWay& way) noexcept {
    const std::int64_t m = way.length_mm / 1000;
    const std::int32_t doublings =
        (m > 1) ? static_cast<std::int32_t>(std::bit_width(static_cast<std::uint64_t>(m)) - 1u) : 0;
    // Octaves from each band up to 18 kHz, and from the cut-off (at least 350 Hz) up to 18 kHz, in hundredths
    static constexpr std::array<std::int32_t, 4> kOctavesBelow18k = {717, 517, 317, 117};
    const std::int32_t cut = std::min(568, 65 * (way.bends + 2 * way.closed_doors));
    std::int32_t best = std::numeric_limits<std::int32_t>::min();
    for (std::size_t b = 0; b < source.size(); ++b) {
        const std::int32_t above = std::max(0, cut - kOctavesBelow18k[b]);
        best = std::max(best, source[b] * 10 - above * 120 / 100);
    }
    return best - 60 * doublings - 45 * way.bends - 180 * way.closed_doors;
}

std::int32_t gates_between(Vec3Mm a, Vec3Mm b, const std::vector<ShutGate>& gates) noexcept {
    std::int32_t crossed = 0;
    for (const auto& gate : gates) {
        // The line is inside the box from the share enter / enter_of of its length to the share leave / leave_of
        std::int64_t enter = 0, enter_of = 1, leave = 1, leave_of = 1;
        bool meets = true;
        for (const auto axis : {&Vec3Mm::x, &Vec3Mm::y, &Vec3Mm::z}) {
            std::int64_t way = b.*axis - a.*axis;
            std::int64_t low = gate.at_mm.*axis - gate.half_mm.*axis - a.*axis;
            std::int64_t high = gate.at_mm.*axis + gate.half_mm.*axis - a.*axis;
            if (way == 0) {
                meets = meets && low <= 0 && high >= 0;
                continue;
            }
            if (way < 0) {
                way = -way;
                std::swap(low, high);
                low = -low;
                high = -high;
            }
            if (low * enter_of > enter * way) {
                enter = low;
                enter_of = way;
            }
            if (high * leave_of < leave * way) {
                leave = high;
                leave_of = way;
            }
        }
        if (meets && enter * leave_of <= leave * enter_of) ++crossed;
    }
    return crossed;
}

int SoundField::add_point(Vec3Mm at_mm) {
    Point p{};
    p.at_mm = at_mm;
    for (auto& level : p.length_mm)
        level.fill(-1);
    points_.push_back(std::move(p));
    return static_cast<int>(points_.size()) - 1;
}

void SoundField::add_leg(int a, int b, bool closed_door) {
    auto& pa = points_[static_cast<std::size_t>(a)];
    auto& pb = points_[static_cast<std::size_t>(b)];
    const std::int64_t len = length_mm(pa.at_mm, pb.at_mm);
    pa.legs.push_back({b, len, closed_door});
    pb.legs.push_back({a, len, closed_door});
}

void SoundField::spread(Vec3Mm source_mm, const std::vector<SoundReach>& from_source, PerceptionWork& work) {
    constexpr int kDoorsStride = kMaxDoors + 1;
    for (auto& p : points_) {
        for (std::uint64_t mask = p.populated_mask; mask != 0ull; mask &= (mask - 1ull)) {
            const unsigned bit = static_cast<unsigned>(std::countr_zero(mask));
            p.length_mm[bit / static_cast<unsigned>(kDoorsStride)][bit % static_cast<unsigned>(kDoorsStride)] = -1;
        }
        p.populated_mask = 0ull;
    }
    struct ActiveState {
        int point{0};
        std::uint8_t doors{0};
    };
    std::array<std::vector<ActiveState>, kMaxUnits + 1> active{};
    for (const auto& first : from_source) {
        const std::size_t u0 = first.closed_door ? static_cast<std::size_t>(kDoorUnits) : 0u;
        const std::uint8_t d0 = first.closed_door ? 1u : 0u;
        auto& p = points_[static_cast<std::size_t>(first.point)];
        const std::uint64_t bit = std::uint64_t{1} << (u0 * static_cast<std::size_t>(kDoorsStride) + d0);
        const bool was_empty = (p.populated_mask & bit) == 0ull;
        p.length_mm[u0][d0] = length_mm(source_mm, p.at_mm);
        p.populated_mask |= bit;
        if (was_empty) active[u0].push_back({first.point, d0});
    }
    // By units of loss: passing a point costs one unit and a closed door four, so each level is final when it is its
    // turn. The shortest way of each level is kept, apart for each number of doors: at the same loss they weaken high
    // tones differently.
    for (std::size_t u = 0; u < kMaxUnits; ++u) {
        for (const auto& st : active[u]) {
            const auto& p = points_[static_cast<std::size_t>(st.point)];
            const std::int64_t here = p.length_mm[u][st.doors];
            for (const auto& leg : p.legs) {
                ++work.path_steps;
                const std::size_t next = u + 1u + (leg.closed_door ? static_cast<std::size_t>(kDoorUnits) : 0u);
                const std::int64_t len = here + leg.length_mm;
                if (next > kMaxUnits || len > kMaxWayMm) continue;
                const std::uint8_t next_doors = static_cast<std::uint8_t>(st.doors + (leg.closed_door ? 1u : 0u));
                auto& dst = points_[static_cast<std::size_t>(leg.to)];
                const std::uint64_t bit = std::uint64_t{1}
                                          << (next * static_cast<std::size_t>(kDoorsStride) + next_doors);
                auto& best = dst.length_mm[next][next_doors];
                if ((dst.populated_mask & bit) == 0ull) {
                    best = len;
                    dst.populated_mask |= bit;
                    if (next < kMaxUnits) active[next].push_back({leg.to, next_doors});
                } else if (len < best) {
                    best = len;
                }
            }
        }
    }
}

std::optional<SoundWay> SoundField::way_through(SoundReach last, Vec3Mm listener_mm, const SoundBandsDb& source) const {
    const auto& p = points_[static_cast<std::size_t>(last.point)];
    if (p.populated_mask == 0ull) return std::nullopt;
    constexpr unsigned kDoorsStride = static_cast<unsigned>(kMaxDoors + 1);
    const std::int64_t last_mm = length_mm(p.at_mm, listener_mm);
    std::optional<SoundWay> best;
    std::int32_t best_level = std::numeric_limits<std::int32_t>::min();
    for (std::uint64_t mask = p.populated_mask; mask != 0ull; mask &= (mask - 1ull)) {
        const unsigned bit = static_cast<unsigned>(std::countr_zero(mask));
        const int u = static_cast<int>(bit / kDoorsStride);
        const int doors = static_cast<int>(bit % kDoorsStride);
        const std::int64_t len = p.length_mm[static_cast<std::size_t>(u)][static_cast<std::size_t>(doors)];
        const SoundWay way{len + last_mm, u - kDoorUnits * doors + 1, doors + (last.closed_door ? 1 : 0)};
        const std::int32_t level = sound_level_ddb(source, way);
        if (!best || level > best_level) {
            best = way;
            best_level = level;
        }
    }
    return best;
}

std::int64_t SoundField::shortest_mm(int point) const {
    const auto& p = points_[static_cast<std::size_t>(point)];
    if (p.populated_mask == 0ull) return -1;
    constexpr unsigned kDoorsStride = static_cast<unsigned>(kMaxDoors + 1);
    std::int64_t best = -1;
    for (std::uint64_t mask = p.populated_mask; mask != 0ull; mask &= (mask - 1ull)) {
        const unsigned bit = static_cast<unsigned>(std::countr_zero(mask));
        const std::int64_t len = p.length_mm[bit / kDoorsStride][bit % kDoorsStride];
        if (best < 0 || len < best) best = len;
    }
    return best;
}

std::optional<ObservationEvidence> perceive_by_hearing_indirect(const HearingQuery& q, const SoundField& field,
                                                                const std::vector<int>& nearby,
                                                                const DistanceMmFn& distance_mm, PerceptionWork& work) {
    const std::int32_t needed = 10 * std::max(q.threshold_db, q.noise_db);
    struct Candidate {
        std::int32_t level;
        int point;
    };
    std::vector<Candidate> candidates;
    for (const int i : nearby) {
        const auto way = field.way_through({i, false}, q.ear_mm, q.source_db);
        if (!way) continue;
        const std::int32_t level = sound_level_ddb(q.source_db, *way);
        if (level >= needed) candidates.push_back({level, i});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return (a.level != b.level) ? (a.level > b.level) : (a.point < b.point);
    });
    // A gate before the listener can make a way quieter than the next one
    Candidate loudest{needed - 1, -1};
    const bool no_gates = q.shut_gates.empty();
    for (const auto& c : candidates) {
        if (loudest.level >= c.level) break;
        const Vec3Mm at = field.point(c.point);
        if (!clear_line(q.ear_mm, at, distance_mm, work)) continue;
        if (no_gates) {
            loudest = c;
            break;
        }
        const auto way =
            field.way_through({c.point, gates_between(q.ear_mm, at, q.shut_gates) > 0}, q.ear_mm, q.source_db);
        const std::int32_t level = way ? sound_level_ddb(q.source_db, *way) : loudest.level;
        if (level > loudest.level) loudest = {level, c.point};
    }
    if (loudest.point < 0) return std::nullopt;
    return ObservationEvidence{q.now,          q.source_id,
                               Sense::Hearing, field.point(loudest.point),
                               false,          std::clamp((loudest.level - needed) * 65'536 / 300, 1, 65'536)};
}

std::optional<ObservationEvidence> perceive_by_hearing(const HearingQuery& q, const SoundField& field,
                                                       const std::vector<int>& nearby, const DistanceMmFn& distance_mm,
                                                       PerceptionWork& work) {
    const std::int32_t needed = 10 * std::max(q.threshold_db, q.noise_db);
    SoundWay straight{length_mm(q.source_mm, q.ear_mm), 0, 0};
    if (sound_level_ddb(q.source_db, straight) < needed) return std::nullopt; // No way is louder than the straight line
    straight.closed_doors = gates_between(q.source_mm, q.ear_mm, q.shut_gates);
    const std::int32_t direct = sound_level_ddb(q.source_db, straight);
    if (direct >= needed && clear_line(q.source_mm, q.ear_mm, distance_mm, work)) {
        return ObservationEvidence{q.now,       q.source_id, Sense::Hearing,
                                   q.source_mm, true,        std::clamp((direct - needed) * 65'536 / 300, 1, 65'536)};
    }
    return perceive_by_hearing_indirect(q, field, nearby, distance_mm, work);
}

std::optional<ObservationEvidence> perceive_by_web_indirect(const HearingQuery& q, const SoundField& field,
                                                            const std::vector<int>& nearby,
                                                            const DistanceMmFn& distance_mm, PerceptionWork& work) {
    std::vector<std::pair<std::int64_t, int>> candidates;
    for (const int i : nearby) {
        const std::int64_t to_point = field.shortest_mm(i);
        const std::int64_t way = to_point + length_mm(field.point(i), q.ear_mm);
        if (to_point >= 0 && way <= kWebReachMm) candidates.emplace_back(way, i);
    }
    std::sort(candidates.begin(), candidates.end());
    for (const auto& [way, i] : candidates) {
        if (clear_line(q.ear_mm, field.point(i), distance_mm, work)) {
            return ObservationEvidence{q.now,          q.source_id,
                                       Sense::Hearing, field.point(i),
                                       false,          static_cast<std::int32_t>(65'536 - 32'768 * way / kWebReachMm)};
        }
    }
    return std::nullopt;
}

std::optional<ObservationEvidence> perceive_by_web(const HearingQuery& q, const SoundField& field,
                                                   const std::vector<int>& nearby, const DistanceMmFn& distance_mm,
                                                   PerceptionWork& work) {
    const std::int64_t straight = length_mm(q.source_mm, q.ear_mm);
    if (straight > kWebReachMm) return std::nullopt;
    if (clear_line(q.source_mm, q.ear_mm, distance_mm, work)) {
        return ObservationEvidence{q.now,          q.source_id,
                                   Sense::Hearing, q.source_mm,
                                   true,           static_cast<std::int32_t>(65'536 - 32'768 * straight / kWebReachMm)};
    }
    return perceive_by_web_indirect(q, field, nearby, distance_mm, work);
}

std::optional<ScentTrace> trace_scent(const world::World& w, ChunkCoord3D room) {
    const auto& chambers = w.Hcal.chambers;
    const auto own = std::find_if(chambers.begin(), chambers.end(), [&](const auto& ch) { return ch.chunk == room; });
    if (own == chambers.end() || own->scent_intensity_q16 < kScentThresholdQ16) return std::nullopt;
    const ChunkCoord3D src = own->scent_source_chunk;
    ScentTrace trace{};
    std::array<std::uint8_t, 24> scope{};
    for (std::size_t i = 0; i < scope.size(); ++i) {
        const auto axis = static_cast<std::uint64_t>((i < 8) ? src.x : ((i < 16) ? src.y : src.z));
        scope[i] = static_cast<std::uint8_t>(axis >> (8 * (i % 8)));
    }
    trace.plume_id = derive_stable_id(w.Omega.world_key, "ISLWE/PLUME", scope);
    trace.upwind = room;
    trace.from_here = src == room;
    trace.strength_q16 = own->scent_intensity_q16;
    if (trace.from_here) return trace;

    const auto index = static_cast<std::uint32_t>(own - chambers.begin());
    std::int32_t strongest = 0;
    for (const auto& c : w.Hcal.conduits) {
        const bool into_b = c.last_air_flux_mL > 0;
        if (c.last_air_flux_mL == 0 || (into_b ? c.node_b : c.node_a) != index) continue;
        const std::uint32_t other = into_b ? c.node_a : c.node_b;
        if (other >= chambers.size()) continue;
        const auto& up = chambers[other];
        const std::int64_t steps =
            std::llabs(up.chunk.x - room.x) + std::llabs(up.chunk.y - room.y) + std::llabs(up.chunk.z - room.z);
        if (steps != 1) continue; // Only a neighbouring room; how to get there is for the route to find
        if (up.scent_intensity_q16 > strongest ||
            (up.scent_intensity_q16 == strongest && strongest > 0 && up.chunk < trace.upwind)) {
            strongest = up.scent_intensity_q16;
            trace.upwind = up.chunk;
        }
    }
    return trace;
}

} // namespace islwe::simulation
