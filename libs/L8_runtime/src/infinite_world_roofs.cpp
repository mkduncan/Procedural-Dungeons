#include "infinite_world_roofs.hpp"

#include "infinite_world_internal.hpp"

#include "islwe/simulation/rock_mechanics.hpp"

#include <algorithm>
#include <cmath>

namespace islwe::runtime {
namespace detail {
namespace {

constexpr float kHeapFootM = 2.2f; // How wide a heap is in the floor
constexpr float kPillarFootM = 1.25f;
constexpr float kCrownM = 8.0f;   // No dome of an old fall goes higher above the roof.
constexpr float kFreeWayM = 1.3f; // Between a pillar or a heap and the middle of a way
constexpr float kBesideStairM = 0.5f;
constexpr float kInsideM = 4.5f; // From the edge of the chunk, where the passages of its neighbours come in

float to_axis_m(const SdfCapsule3f& c, float x, float z) noexcept {
    const float dx = c.bx - c.ax, dz = c.bz - c.az;
    const float t = std::clamp(((x - c.ax) * dx + (z - c.az) * dz) / std::max(dx * dx + dz * dz, 1e-4f), 0.0f, 1.0f);
    return det_hypot_f(x - c.ax - t * dx, z - c.az - t * dz);
}

} // namespace

float room_for_care_m(const ChunkPlan& p, float x, float z) noexcept {
    float room = std::min({x, z, kChunkM - x, kChunkM - z}) - kInsideM;
    for (const auto& c : p.horiz_capsules)
        room = std::min(room, to_axis_m(c, x, z) - kFreeWayM);
    for (const auto* others : {&p.spiral_ramps, &p.vertical_shafts}) {
        for (const auto& c : *others)
            room = std::min(room, to_axis_m(c, x, z) - std::max(c.ra, c.rb) - kBesideStairM);
    }
    if (p.archetype == ChunkArchetype::DelverMine) {
        room = std::min(room, std::max(std::fabs(x - p.hub_lx) - 4.0f, std::fabs(z - p.hub_lz) - 6.0f));
    } else if (p.archetype == ChunkArchetype::CrystalRift || p.archetype == ChunkArchetype::SeleniteGeode) {
        for (const auto& [dx, dz] :
             std::array<std::array<float, 2>, 4>{{{3.0f, -2.5f}, {-3.8f, 2.8f}, {1.2f, 4.2f}, {-4.5f, -3.6f}}})
            room = std::min(room, det_hypot_f(x - p.hub_lx - dx, z - p.hub_lz - dz) - 1.0f);
    }
    return room;
}

std::vector<SdfCapsule3f> roof_care_capsules(const ChunkPlan& plan) {
    std::vector<SdfCapsule3f> rock;
    const float x = plan.roof_care_lx, z = plan.roof_care_lz, fl = plan.floor_ly, roof = plan.roof_care_roof_ly;
    const auto bed = [&](float at_x, float at_z) { return eval_chamber_floor_ly(plan, at_x, at_z); }; // Of a lake too
    const auto add = [&](float ax, float ay, float az, float ra, float bx, float by, float bz, float rb) {
        SdfCapsule3f c{};
        c.ax = ax, c.ay = ay, c.az = az, c.ra = ra;
        c.bx = bx, c.by = by, c.bz = bz, c.rb = rb;
        c.has_floor = false;
        c.mat_id = plan.primary_mat_id;
        const float pad = std::max(ra, rb) + 0.20f;
        c.bounds = Aabb3f{std::min(ax, bx) - pad, std::min(ay, by) - pad, std::min(az, bz) - pad,
                          std::max(ax, bx) + pad, std::max(ay, by) + pad, std::max(az, bz) + pad};
        rock.push_back(c);
    };
    if (plan.roof_care == RoofCare::Pillar) { // Wide where it meets the floor and the roof, narrow between
        const float wide = plan.roof_care_r, waist_y = fl + 0.45f * (roof - fl);
        add(x, bed(x, z) - 0.6f, z, wide, x, waist_y, z, 0.64f * wide);
        add(x, roof + 0.6f, z, 1.08f * wide, x, waist_y, z, 0.64f * wide); // Each grows out of the rock.
    } else if (plan.roof_care == RoofCare::OldFall) { // A cone of rubble with two lesser ones at its foot
        const float wide = plan.roof_care_r;
        add(x, bed(x, z) - 0.9f, z, wide, x, fl + 1.0f, z, 0.32f * wide);
        const float to_x = plan.hub_lx - x, to_z = plan.hub_lz - z, far = std::max(det_hypot_f(to_x, to_z), 0.01f);
        const float side_x = -to_z / far, side_z = to_x / far;
        const auto lesser = [&](float out_m, float top_m, float up_m, float foot_r, float top_r) {
            const float foot_x = x + out_m * wide * side_x, foot_z = z + out_m * wide * side_z;
            add(foot_x, bed(foot_x, foot_z) - 0.5f, foot_z, foot_r * wide, x + top_m * wide * side_x, fl + up_m,
                z + top_m * wide * side_z, top_r * wide);
        };
        lesser(0.50f, 0.45f, 0.45f, 0.50f, 0.20f);
        lesser(-0.46f, -0.40f, 0.25f, 0.54f, 0.24f);
    }
    return rock;
}

std::array<float, 2> beside_roof_care(const ChunkPlan& plan, float lx, float lz, float radius_m,
                                      const std::function<bool(float, float)>& taken) {
    if (plan.roof_care == RoofCare::None) return {lx, lz};
    const float dx = lx - plan.roof_care_lx, dz = lz - plan.roof_care_lz;
    const float away = plan.roof_care_r + radius_m + 0.25f;
    if (det_hypot_f(dx, dz) >= away) return {lx, lz};
    const float first = (det_hypot_f(dx, dz) > 0.05f)
                            ? det_atan2_f(dz, dx)
                            : det_atan2_f(plan.hub_lz - plan.roof_care_lz, plan.hub_lx - plan.roof_care_lx);
    const auto free = [&](float x, float z) {
        const auto off_shaft = [&](bool open, float sx, float sz, float r) {
            return !open || det_hypot_f(x - sx, z - sz) >= r + radius_m + 0.8f;
        };
        return det_hypot_f(x - plan.hub_lx, z - plan.hub_lz) <= 0.75f * std::min(plan.hub_rx, plan.hub_rz) &&
               off_shaft(plan.portal_down, plan.down_shaft_lx, plan.down_shaft_lz, plan.down_shaft_r) &&
               off_shaft(plan.portal_up, plan.up_shaft_lx, plan.up_shaft_lz, plan.up_shaft_r);
    };
    std::optional<std::array<float, 2>> beside_others;
    for (int turn = 0; turn < 24; ++turn) { // To its own side first, then further round on both
        const int out = (turn + 1) / 2;
        const float angle = first + ((turn % 2 == 0) ? 1.0f : -1.0f) * static_cast<float>(out) * kPiF / 12.0f;
        const float x = plan.roof_care_lx + det_cos_f(angle) * away, z = plan.roof_care_lz + det_sin_f(angle) * away;
        if (!free(x, z)) continue;
        if (!taken || !taken(x, z)) return {x, z};
        if (!beside_others) beside_others = {x, z};
    }
    return beside_others.value_or(std::array<float, 2>{lx, lz});
}

} // namespace detail

using namespace detail;

std::int32_t room_span_mm(const ChunkPlan& plan) noexcept {
    return static_cast<std::int32_t>(
        std::clamp(std::llround(static_cast<double>(plan.hub_rx) * 650.0), 5200LL, 9200LL));
}

// Nature has had long enough with the roof of a room that is too wide for its rock (§6.3, §9.3): a part of it fell and
// left a dome that stands above its heap, or it rests on a pillar. Halls of masonry hold themselves, and a great
// cavern has its own arch.
void InfiniteWorldStreamer::plan_roof_care(ChunkPlan& plan, const MegaCavernVaultSpec& vault) const {
    if (plan.archetype == ChunkArchetype::AncientDungeon || plan.archetype == ChunkArchetype::SubterraneanSettlement)
        return;
    const bool mine = plan.archetype == ChunkArchetype::DelverMine;
    const std::int32_t span_mm = room_span_mm(plan);
    const std::int32_t need_mm = simulation::structure::support_needed_mm(
        simulation::structure::span_of_room(plan.geo, span_mm, simulation::structure::timber_of_room_mm(mine), 80));
    if (need_mm == 0) return;

    const ChunkCoord3D c = plan.coord;
    const auto dice = [&](std::uint32_t salt) { return keyed_unit(world_key_, plan.macro_shift, c.x, c.y, c.z, salt); };
    const auto lobes = plan.secondary_lobes;
    const auto in_vault = [&](float x, float y, float z) {
        return vault.active &&
               ChunkEvalAccelerator::eval_mega_cavern_vault_m_d(vault, chunk_local_f_to_mm(c, x, y, z)) > 0.0;
    };
    const auto rock_at = [&](float x, float y, float z) { // More than 0 is air.
        if (in_vault(x, y, z)) return 1.0;
        std::array<std::shared_ptr<const ChunkPlan>, 27> only_this{};
        only_this[13] = std::shared_ptr<const ChunkPlan>(std::shared_ptr<void>{}, &plan);
        const Vec3Mm at = chunk_local_f_to_mm(c, x, y, z);
        return ChunkEvalAccelerator::eval_plans_mm_d(world_key_, plan.macro_shift, at, only_this, nullptr, {}, false);
    };
    // On the floor or in the lake of this room, with its roof above it and not that of a shaft or a great cavern
    const auto roof_above = [&](float x, float z) -> float {
        constexpr float kStepM = 0.2f;
        const float bed = eval_chamber_floor_ly(plan, x, z);
        if (rock_at(x, bed - 0.5f, z) > 0.0 || rock_at(x, bed + 0.5f, z) <= 0.0) return 0.0f;
        float y = plan.floor_ly + 1.0f;
        while (y < kChunkM - 4.0f && rock_at(x, y, z) > 0.0)
            y += kStepM;
        if (y >= kChunkM - 4.0f || y - plan.floor_ly <= 2.6f) return 0.0f;
        for (float up = 1.0f; up <= kCrownM; up += 1.0f) // A dome must not open into a great cavern above.
            if (in_vault(x, y + up, z)) return 0.0f;
        return y;
    };
    // A pillar parts a span in two, so it cannot give much more than half of it. A mine is a room with pillars.
    const bool heap_first = !mine && (need_mm > span_mm / 2 + 700 || dice(871u) < 0.5f);
    for (const bool heap : {heap_first, !heap_first}) {
        if (heap && mine) continue;
        plan.secondary_lobes = lobes;
        // The dome takes the place of the second bay: a room has at most two.
        if (heap && lobes.size() > 1u) plan.secondary_lobes.resize(1u);
        const float want = heap ? kHeapFootM : kPillarFootM;
        float best_room = 0.0f, best_x = 0.0f, best_z = 0.0f, best_roof = 0.0f;
        const float first = dice(872u) * 2.0f * kPiF;
        for (int ring = 0; ring < 4 && best_room < want; ++ring) {
            for (int turn = 0; turn < 24 && best_room < want; ++turn) {
                const float angle = first + static_cast<float>(turn) * kPiF / 12.0f;
                const float out_m = std::min(3.8f + 1.1f * static_cast<float>(ring), plan.hub_rx - 3.0f);
                const float x = plan.hub_lx + det_cos_f(angle) * out_m, z = plan.hub_lz + det_sin_f(angle) * out_m;
                const float room = std::min(room_for_care_m(plan, x, z), want);
                if (room <= best_room || room < (heap ? want : 0.5f)) continue;
                const float roof = roof_above(x, z);
                if (roof == 0.0f) continue;
                best_room = room, best_x = x, best_z = z, best_roof = roof;
            }
        }
        if (best_room == 0.0f) continue;
        plan.roof_care = heap ? RoofCare::OldFall : RoofCare::Pillar;
        plan.roof_care_lx = best_x, plan.roof_care_lz = best_z;
        plan.roof_care_r = best_room, plan.roof_care_roof_ly = best_roof;
        break;
    }
    if (plan.roof_care == RoofCare::None) {
        plan.secondary_lobes = lobes;
        return;
    }
    const float x = plan.roof_care_lx, z = plan.roof_care_lz;
    std::erase_if(plan.mycelial_webs, [&](const std::array<float, 3>& web) {
        return det_hypot_f(web[0] - x, web[2] - z) < plan.roof_care_r + 0.6f;
    });
    if (plan.roof_care != RoofCare::OldFall) return;

    SdfLobe3f dome{};
    dome.cx = x, dome.cy = plan.roof_care_roof_ly - 0.9f, dome.cz = z;
    dome.rx = dome.rz = plan.roof_care_r + 0.1f;
    dome.ry = 2.9f;
    constexpr float kPadM = 3.2f;
    dome.bounds = {x - dome.rx - kPadM, dome.cy - dome.ry - kPadM, z - dome.rz - kPadM,
                   x + dome.rx + kPadM, dome.cy + dome.ry + kPadM, z + dome.rz + kPadM};
    plan.secondary_lobes.push_back(dome);

    // Blocks that rolled off the heap, each with a body
    constexpr Vec3Mm kBlockHalfMm{380LL, 200LL, 250LL};
    const float first = dice(873u) * 2.0f * kPiF;
    for (std::uint32_t i = 0; i < 5u; ++i) {
        const float angle = first + (static_cast<float>(i) + 0.5f * dice(874u + i)) * 2.0f * kPiF / 5.0f;
        const float out_m = plan.roof_care_r + 0.35f + 0.5f * dice(880u + i);
        const float bx = x + det_cos_f(angle) * out_m, bz = z + det_sin_f(angle) * out_m;
        if (room_for_care_m(plan, bx, bz) < 0.35f) continue;
        const float bed = eval_chamber_floor_ly(plan, bx, bz);
        float by = bed + 0.5f;
        while (by > bed - 0.5f && rock_at(bx, by, bz) > 0.0)
            by -= 0.05f;
        if (by <= bed - 0.5f || rock_at(bx, by + 0.6f, bz) <= 0.0) continue;
        // The ready-made block is of pale limestone, hewn for a wall.
        plan.laid_things.push_back({kTplDamagedLimestone, bx, by, bz, 0.0f, 1.0f, plan.rock_r / 0.62f,
                                    plan.rock_g / 0.58f, plan.rock_b / 0.50f, true});
        SolidColliderMm body{};
        body.shape = ColliderShape::Box;
        body.local_mm = chunk_local_f_to_mm({}, bx, by, bz);
        body.local_mm.y += kBlockHalfMm.y;
        body.half_extents_mm = kBlockHalfMm;
        body.mat_id = 1u;
        plan.prop_colliders.push_back(body);
    }
}

} // namespace islwe::runtime
