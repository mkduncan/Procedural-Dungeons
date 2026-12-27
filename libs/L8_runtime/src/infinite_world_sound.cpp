#include "infinite_world_internal.hpp"

#include <algorithm>

namespace islwe::runtime::detail {

namespace {

Vec3Mm in_world(ChunkCoord3D c, Vec3Mm at) noexcept {
    return {c.x * kChunkExtentMm + at.x, c.y * kChunkExtentMm + at.y, c.z * kChunkExtentMm + at.z};
}

bool within(Vec3Mm a, Vec3Mm b, std::int64_t mm) noexcept {
    const std::int64_t x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z < mm * mm;
}

} // namespace

std::optional<SolidColliderMm> gate_for_sound(const ChunkPlan& p) {
    const auto gate = std::find_if(p.prop_colliders.begin(), p.prop_colliders.end(),
                                   [](const SolidColliderMm& c) { return c.is_gate; });
    if (gate == p.prop_colliders.end()) return std::nullopt;
    // The passage runs from the middle of the room to 3.2 m beyond the border (add_horiz_tunnel)
    const double gate_lz = static_cast<double>(gate->local_mm.z) * 0.001;
    const double mouth_lx = static_cast<double>(p.portal_n_u);
    const double here_lx = static_cast<double>(p.hub_lx) + (mouth_lx - static_cast<double>(p.hub_lx)) *
                                                               (static_cast<double>(p.hub_lz) - gate_lz) /
                                                               (static_cast<double>(p.hub_lz) + 3.2);
    const double wide_m = std::max(3.3, static_cast<double>(p.portal_n_r)) * 1.1 + 0.3; // It crosses at an angle
    SolidColliderMm whole = *gate;
    whole.local_mm = {std::llround((mouth_lx + here_lx) * 500.0), kChunkExtentMm / 2, gate->local_mm.z};
    whole.half_extents_mm = {std::llround(std::fabs(mouth_lx - here_lx) * 500.0 + wide_m * 1000.0), kChunkExtentMm / 2,
                             gate->half_extents_mm.z};
    return whole;
}

SoundRoom measure_sound_room(const ChunkPlan& p, const simulation::DistanceMmFn& rock_mm,
                             simulation::PerceptionWork& work) {
    SoundRoom room;
    auto add = [&](float lx, float ly, float lz, std::int64_t apart_mm) -> int {
        const Vec3Mm at = chunk_local_f_to_mm(ChunkCoord3D{}, lx, ly, lz);
        const bool inside = std::min({at.x, at.y, at.z}) >= 0 && std::max({at.x, at.y, at.z}) <= kChunkExtentMm;
        if (!inside || room.points_mm.size() >= SoundRoom::kMaxPoints) return -1;
        for (const Vec3Mm& other : room.points_mm)
            if (within(at, other, apart_mm)) return -1;
        ++work.distance_samples;
        if (rock_mm(in_world(p.coord, at)) <= 300) return -1;
        room.points_mm.push_back(at);
        return static_cast<int>(room.points_mm.size()) - 1;
    };
    // The mouths of its passages, on the border to the next room
    if (p.portal_w) room.mouth[0] = add(0.0f, p.portal_w_v, p.portal_w_u, 0);
    if (p.portal_e) room.mouth[1] = add(kChunkM, p.portal_e_v, p.portal_e_u, 0);
    if (p.portal_down) room.mouth[2] = add(p.down_shaft_lx, 0.0f, p.down_shaft_lz, 0);
    if (p.portal_up) room.mouth[3] = add(p.up_shaft_lx, kChunkM, p.up_shaft_lz, 0);
    if (p.portal_n) room.mouth[4] = add(p.portal_n_u, p.portal_n_v, 0.0f, 0);
    if (p.portal_s) room.mouth[5] = add(p.portal_s_u, p.portal_s_v, kChunkM, 0);
    // The middle, the ends of the shafts, and the bends of the passages, at the height of an ear
    const float ear_ly = p.floor_ly + 1.6f;
    add(p.hub_lx, ear_ly, p.hub_lz, 1'000);
    if (p.portal_down) add(p.down_shaft_lx, ear_ly, p.down_shaft_lz, 1'000);
    if (p.portal_up) add(p.up_shaft_lx, ear_ly, p.up_shaft_lz, 1'000);
    for (const auto& way : p.horiz_capsules) {
        add(way.ax, way.ay, way.az, 2'000);
        add(way.bx, way.by, way.bz, 2'000);
    }
    // The portcullis stands inside its room, a few metres behind the mouth of the passage
    const auto gate = gate_for_sound(p);
    auto passes_gate = [&](Vec3Mm a, Vec3Mm b) {
        if (!gate) return false;
        const std::int64_t north_z = gate->local_mm.z - gate->half_extents_mm.z;
        const std::int64_t south_z = gate->local_mm.z + gate->half_extents_mm.z;
        if (std::max(a.z, b.z) < north_z || std::min(a.z, b.z) > south_z) return false;
        return !simulation::clear_line(
            a, b, [&](Vec3Mm at) { return std::llround(eval_collider_mm_d(*gate, at)); }, work);
    };
    for (std::size_t i = 0; i < room.points_mm.size(); ++i) {
        for (std::size_t j = i + 1; j < room.points_mm.size(); ++j) {
            const Vec3Mm a = room.points_mm[i], b = room.points_mm[j];
            if (simulation::clear_line(in_world(p.coord, a), in_world(p.coord, b), rock_mm, work)) {
                room.legs.push_back({static_cast<std::uint8_t>(i), static_cast<std::uint8_t>(j), passes_gate(a, b)});
            }
        }
    }
    return room;
}

SoundNet join_sound_rooms(const std::map<ChunkCoord3D, SoundRoom>& rooms,
                          const std::function<bool(ChunkCoord3D)>& gate_shut) {
    SoundNet net;
    for (const auto& [c, room] : rooms) {
        auto& mine = net.points[c];
        for (std::size_t i = 0; i < room.points_mm.size(); ++i) {
            const Vec3Mm at = in_world(c, room.points_mm[i]);
            const auto m = std::find(room.mouth.begin(), room.mouth.end(), static_cast<int>(i));
            const auto side = static_cast<std::size_t>(m - room.mouth.begin());
            int point = -1;
            // The room on the lower side of a passage comes first in the map; both share the point on the border
            if (m != room.mouth.end() && side % 2u == 0u) {
                const ChunkCoord3D lower{c.x - (side == 0u ? 1 : 0), c.y - (side == 2u ? 1 : 0),
                                         c.z - (side == 4u ? 1 : 0)};
                if (const auto it = rooms.find(lower); it != rooms.end()) {
                    const int twin = it->second.mouth[side + 1u];
                    if (twin >= 0 &&
                        within(at, in_world(lower, it->second.points_mm[static_cast<std::size_t>(twin)]), 100)) {
                        point = net.points[lower][static_cast<std::size_t>(twin)];
                    }
                }
            }
            if (point < 0) point = net.field.add_point(at);
            mine.push_back(point);
        }
        for (const auto& leg : room.legs)
            net.field.add_leg(mine[leg.a], mine[leg.b], leg.through_gate && gate_shut(c));
    }
    return net;
}

} // namespace islwe::runtime::detail
