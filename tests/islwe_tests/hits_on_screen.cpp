#ifndef ISLWE_HEADLESS_ONLY
#include "test_harness.hpp"

#include "hit_marks.hpp"
#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/geometry/sparse_volume.hpp"
#include "islwe/render/hud_canvas.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::FpsControllerState;
using runtime::InfiniteWorldStreamer;
using runtime::InteractiveKind;
using runtime::WorldInteractiveEntity;

constexpr double kDeg = 180.0 / std::numbers::pi;
constexpr float kStepS = 1.0f / 60.0f;
constexpr double kToleranceDeg = 15.0;

// Clockwise from north (-Z) as seen from above
double compass_deg(double dx, double dz) {
    return std::atan2(dx, -dz) * kDeg;
}

double apart_deg(double a, double b) {
    return std::fabs(std::remainder(a - b, 360.0));
}

struct DrawnMark {
    double x{0.0}, y{0.0}; // Its middle, in pixels
    double bearing_deg{0.0};
    std::size_t strokes{0};
};

// The marks as they stand on a screen of 1280 x 720, found again from what is drawn: a mark's strokes lie together
std::vector<DrawnMark> drawn_marks(const FpsControllerState& ctrl, Vec3Mm player_mm, float yaw) {
    render::HudCanvas hud(1280u, 720u, nullptr);
    game::draw_hit_marks(hud, 1.0f, ctrl, player_mm, yaw);
    std::vector<DrawnMark> marks;
    const auto& v = hud.vertices();
    for (std::size_t i = 0; i + 6u <= v.size(); i += 6u) {
        double x = 0.0, y = 0.0;
        for (std::size_t k = 0; k < 6u; ++k) {
            x += (static_cast<double>(v[i + k].x) + 1.0) * 640.0 / 6.0;
            y += (static_cast<double>(v[i + k].y) + 1.0) * 360.0 / 6.0;
        }
        CHECK_MSG(x > 0.0 && x < 1280.0 && y > 0.0 && y < 720.0, "3.39: a mark must stay on the screen");
        auto near = std::find_if(marks.begin(), marks.end(), [&](const DrawnMark& m) {
            const double n = static_cast<double>(m.strokes);
            return std::hypot(m.x / n - x, m.y / n - y) < 90.0;
        });
        if (near == marks.end()) near = marks.insert(marks.end(), DrawnMark{});
        near->x += x;
        near->y += y;
        ++near->strokes;
    }
    for (DrawnMark& m : marks) {
        m.x /= static_cast<double>(m.strokes);
        m.y /= static_cast<double>(m.strokes);
        m.bearing_deg = std::atan2(m.x - 640.0, 360.0 - m.y) * kDeg;
    }
    return marks;
}

struct Player {
    float lx{0.0f}, ly{0.0f}, lz{0.0f};
    FpsControllerState ctrl{};

    [[nodiscard]] Vec3Mm eye_mm(const InfiniteWorldStreamer& st) const {
        const ChunkCoord3D c = st.origin_chunk();
        return {c.x * kChunkExtentMm + std::llround(static_cast<double>(lx) * 1000.0),
                c.y * kChunkExtentMm + std::llround(static_cast<double>(ly) * 1000.0),
                c.z * kChunkExtentMm + std::llround(static_cast<double>(lz) * 1000.0)};
    }
    void stand(InfiniteWorldStreamer& st, float x, float feet_y, float z) {
        lx = x;
        ly = feet_y + 1.68f;
        lz = z;
        const auto clock = ctrl.combat_clock_ms; // A creature that is about to bite reads it
        ctrl = {};
        ctrl.combat_clock_ms = clock;
        ctrl.grounded = true;
        st.sync_authoritative_body_from_local(lx, ly, lz, ctrl);
    }
    void step(InfiniteWorldStreamer& st, bool crouch = false) {
        st.step_fps_controller(lx, ly, lz, ctrl, 0.0f, 0.0f, 0.0f, false, false, crouch, false, kStepS);
    }
};

// One mark on the screen, within 15 degrees of the place the hit came from
void check_points_at(const Player& p, InfiniteWorldStreamer& st, Vec3Mm source_mm, float yaw, const std::string& what) {
    const Vec3Mm eye = p.eye_mm(st);
    const double want =
        compass_deg(static_cast<double>(source_mm.x - eye.x), static_cast<double>(source_mm.z - eye.z)) -
        static_cast<double>(yaw) * kDeg;
    const auto marks = drawn_marks(p.ctrl, eye, yaw);
    CHECK_MSG(marks.size() == 1u && apart_deg(marks[0].bearing_deg, want) <= kToleranceDeg,
              "3.39: " + what + ": want one mark at " + std::to_string(std::remainder(want, 360.0)) + " deg, got " +
                  std::to_string(marks.size()) +
                  (marks.empty() ? std::string{} : " at " + std::to_string(marks[0].bearing_deg)));
}

// The second after a hit: the camera turns all the time, the mark keeps to its place in the world, and then it goes
void turn_through_the_second(Player& p, InfiniteWorldStreamer& st, Vec3Mm source_mm, float yaw, float turn_per_step,
                             const std::string& what) {
    for (int step = 1; step <= 62; ++step) {
        p.step(st);
        yaw += turn_per_step;
        if (step <= 58) {
            if (step % 6 == 0) check_points_at(p, st, source_mm, yaw, what + ", step " + std::to_string(step));
        } else if (step >= 61) {
            CHECK_MSG(drawn_marks(p.ctrl, p.eye_mm(st), yaw).empty(), "3.39: " + what + ": gone after one second");
        }
    }
}

void bites() {
    const Seed128 seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
    constexpr ChunkCoord3D c{-1, 0, 0};
    InfiniteWorldStreamer st(seed, 1u, 0u, 320u);
    float lx = 16.384f, ly = 12.4f, lz = 16.384f;
    st.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, false);
    st.flush_streaming();
    auto spider = [&]() -> std::optional<WorldInteractiveEntity> {
        for (const auto& e : st.snapshot_entities()) {
            if (e.active && e.home_chunk == c && e.kind == InteractiveKind::HostilePredator) return e;
        }
        return std::nullopt;
    };
    const auto home = spider();
    CHECK_MSG(home.has_value(), "3.39: expected a spider in {-1,0,0}");
    if (!home) return;
    // Room around it on a level floor, so that a player can stand on every side
    const Vec3Mm local{home->pos_mm.x - c.x * kChunkExtentMm, home->pos_mm.y - c.y * kChunkExtentMm,
                       home->pos_mm.z - c.z * kChunkExtentMm};
    geometry::SdfEditDelta edit{};
    edit.kind = geometry::SdfEditKind::CarveSphere;
    edit.local_center_mm = Vec3Mm{local.x, local.y + 1'500LL, local.z};
    edit.radius_mm = 4'200;
    edit.tick = 100LL * kTicksPerMillisecond;
    st.apply_chunk_edit(c, edit);
    edit = {};
    edit.kind = geometry::SdfEditKind::PlaceMasonry;
    edit.local_center_mm = Vec3Mm{local.x, local.y - 1'000LL, local.z};
    edit.half_extents_mm = Vec3Mm{4'500LL, 1'000LL, 4'500LL};
    edit.mat_id = 1u;
    edit.tick = 101LL * kTicksPerMillisecond;
    st.apply_chunk_edit(c, edit);

    std::size_t bitten = 0;
    Player p{};
    for (int k = 0; k < 8; ++k) {
        const auto before = spider();
        if (!before) break;
        const double from = static_cast<double>(k) * 45.0 / kDeg; // The spider as the player sees it
        const float feet_y = static_cast<float>(before->pos_mm.y - c.y * kChunkExtentMm) * 0.001f;
        p.stand(st,
                static_cast<float>(static_cast<double>(before->pos_mm.x - c.x * kChunkExtentMm) * 0.001 -
                                   1.75 * std::sin(from)),
                feet_y,
                static_cast<float>(static_cast<double>(before->pos_mm.z - c.z * kChunkExtentMm) * 0.001 +
                                   1.75 * std::cos(from)));
        const float yaw = 0.4f * static_cast<float>(k);
        for (int i = 0; i < 60; ++i) {
            for (int sub = 0; sub < 3; ++sub)
                p.step(st);
            const auto now = spider();
            p.ctrl.footstep_this_frame = true; // It hears a player behind its back too
            p.ctrl.footstep_db = 60;
            runtime::LivingWorldAudioEvents ev{};
            st.step_living_entities(p.lx, p.ly, p.lz, p.ctrl, 0.05f, nullptr, nullptr, &ev);
            if (!ev.player_attacked || !now) continue;
            ++bitten;
            const std::string what = "bite " + std::to_string(k * 45) + " deg";
            check_points_at(p, st, now->pos_mm, yaw, what);
            const std::string side = game::new_hit_side(p.ctrl, runtime::HitKind::Bite, p.eye_mm(st), yaw);
            CHECK_MSG(side.starts_with("from "),
                      std::string("3.39: ").append(what).append(": the caption must name the side, got ").append(side));
            turn_through_the_second(p, st, now->pos_mm, yaw, (k % 2 == 0) ? 0.07f : -0.05f, what);
            break;
        }
    }
    CHECK_MSG(bitten == 8u, "3.39: expected a bite from each of eight sides, got " + std::to_string(bitten));
}

void darts() {
    const Seed128 seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
    constexpr ChunkCoord3D c{1, 0, -2};
    InfiniteWorldStreamer st(seed, 1u, 0u, 320u);
    float lx = 16.384f, ly = 12.4f, lz = 16.384f;
    st.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, false);
    st.flush_streaming();
    std::optional<WorldInteractiveEntity> trap;
    for (const auto& e : st.snapshot_entities()) {
        if (!trap && e.active && e.home_chunk == c && e.kind == InteractiveKind::PressureTrap) trap = e;
    }
    CHECK_MSG(trap.has_value(), "3.39: expected a trap in {1,0,-2}");
    if (!trap) return;
    const float tx = static_cast<float>(trap->pos_mm.x - c.x * kChunkExtentMm) * 0.001f;
    const float ty = static_cast<float>(trap->pos_mm.y - c.y * kChunkExtentMm) * 0.001f;
    const float tz = static_cast<float>(trap->pos_mm.z - c.z * kChunkExtentMm) * 0.001f;
    std::size_t hits = 0;
    for (int k = 0; k < 8; ++k) {
        Player p{};
        const double at = static_cast<double>(k) * 45.0 / kDeg;
        p.stand(st, tx + static_cast<float>(0.4 * std::sin(at)), ty, tz - static_cast<float>(0.4 * std::cos(at)));
        // The trap winds up again for 3.2 seconds; crouching does not set it off
        p.ctrl.crouching = true;
        for (int i = 0; i < 70 && k > 0; ++i)
            st.step_living_entities(p.lx, p.ly, p.lz, p.ctrl, 0.05f);
        p.ctrl.crouching = false;
        const float yaw = 0.785f * static_cast<float>(k) + 0.2f;
        runtime::LivingWorldAudioEvents ev{};
        st.step_living_entities(p.lx, p.ly, p.lz, p.ctrl, 0.05f, nullptr, nullptr, &ev);
        if (!ev.trap_triggered) continue;
        ++hits;
        const std::string what = "dart " + std::to_string(k * 45) + " deg";
        // It comes out of a wall that can be seen from the trap
        const auto mark = std::find_if(p.ctrl.hit_marks.begin(), p.ctrl.hit_marks.end(),
                                       [](const runtime::HitMark& m) { return m.left_s > 0.0f; });
        CHECK_MSG(mark != p.ctrl.hit_marks.end(), "3.39: " + what + ": no mark");
        if (mark == p.ctrl.hit_marks.end()) continue;
        const Vec3Mm wall = mark->source.from_mm;
        CHECK_MSG(std::llabs(st.eval_collision_sdf_mm(wall)) <= 60LL, "3.39: " + what + ": must come out of a wall");
        for (int s = 1; s < 10; ++s) {
            const Vec3Mm between{trap->pos_mm.x + (wall.x - trap->pos_mm.x) * s / 10, wall.y,
                                 trap->pos_mm.z + (wall.z - trap->pos_mm.z) * s / 10};
            CHECK_MSG(st.eval_collision_sdf_mm(between) > 0LL,
                      "3.39: " + what + ": rock between the wall and the trap");
        }
        check_points_at(p, st, wall, yaw, what);
        CHECK(!game::new_hit_side(p.ctrl, runtime::HitKind::Dart, p.eye_mm(st), yaw).empty());
        turn_through_the_second(p, st, wall, yaw, 0.06f, what);
    }
    CHECK_MSG(hits == 8u, "3.39: expected a dart on each of eight places, got " + std::to_string(hits));
}

void blasts() {
    const Seed128 seed = seed128_from_u64(42ull, 0ull);
    auto rules = config::resolve_rule_stack("default", seed);
    CHECK(rules.has_value());
    if (!rules) return;
    constexpr ChunkCoord3D c{0, 0, 0};
    world::World w = world::World::create(seed, *rules);
    InfiniteWorldStreamer st(seed, 1u, 0u, 320u);
    st.set_attached_world(&w);
    float lx = 16.384f, ly = 12.4f, lz = 16.384f;
    st.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, false);
    st.flush_streaming();
    st.sync_chunk_to_world(w, c);
    const auto plan = st.ensure_plan(c.x, c.y, c.z);
    auto fill_with_firedamp = [&]() {
        for (auto& ch : w.Hcal.chambers) {
            if (ch.chunk != c) continue;
            for (auto& zone : ch.gas_umol) {
                zone.fill(0LL);
                zone[static_cast<std::size_t>(world::GasSpecies::N2)] = 710'000'000LL;
                zone[static_cast<std::size_t>(world::GasSpecies::O2)] = 200'000'000LL;
                zone[static_cast<std::size_t>(world::GasSpecies::CH4)] = 90'000'000LL;
            }
        }
    };
    auto throw_flare = [&](const Player& p, double bearing) {
        st.throw_flare_or_stone(p.lx, p.ly, p.lz, static_cast<float>(std::sin(bearing)), 0.0f,
                                static_cast<float>(-std::cos(bearing)), true);
    };
    auto far_away = [&](const Player& p, double bearing) {
        const Vec3Mm eye = p.eye_mm(st);
        return Vec3Mm{eye.x + std::llround(1.0e6 * std::sin(bearing)), eye.y,
                      eye.z - std::llround(1.0e6 * std::cos(bearing))};
    };
    std::size_t hits = 0;
    for (int k = 0; k < 8; ++k) {
        Player p{};
        p.stand(st, plan->hub_lx, plan->floor_ly, plan->hub_lz);
        fill_with_firedamp();
        const double from = static_cast<double>(k) * 45.0 / kDeg;
        const float yaw = 1.1f * static_cast<float>(k);
        throw_flare(p, from);
        const Vec3Mm direction_mm = far_away(p, from);
        runtime::LivingWorldAudioEvents ev{};
        st.step_living_entities(p.lx, p.ly, p.lz, p.ctrl, 0.05f, nullptr, nullptr, &ev);
        if (!ev.firedamp_deflagration || p.ctrl.health_hp >= 100.0f) continue;
        ++hits;
        const std::string what = "blast " + std::to_string(k * 45) + " deg";
        check_points_at(p, st, direction_mm, yaw, what);
        CHECK(!game::new_hit_side(p.ctrl, runtime::HitKind::Blast, p.eye_mm(st), yaw).empty());
        // The blast throws the player straight away from it, so its bearing stays
        turn_through_the_second(p, st, direction_mm, yaw, -0.08f, what);
    }
    CHECK_MSG(hits == 8u, "3.39: expected a blast from each of eight sides, got " + std::to_string(hits));

    // Two hits from two sides show two marks
    Player p{};
    p.stand(st, plan->hub_lx, plan->floor_ly, plan->hub_lz);
    for (const double from : {0.25 * std::numbers::pi, -0.75 * std::numbers::pi}) {
        fill_with_firedamp(); // Each blast burns it
        p.ctrl.health_hp = 100.0f;
        throw_flare(p, from);
        st.step_living_entities(p.lx, p.ly, p.lz, p.ctrl, 0.05f);
    }
    const auto marks = drawn_marks(p.ctrl, p.eye_mm(st), 0.3f);
    CHECK_MSG(marks.size() == 2u,
              "3.39: two hits from two sides must show two marks, got " + std::to_string(marks.size()));
    for (const double want : {45.0 - 0.3 * kDeg, -135.0 - 0.3 * kDeg}) {
        CHECK_MSG(std::any_of(marks.begin(), marks.end(),
                              [&](const DrawnMark& m) { return apart_deg(m.bearing_deg, want) <= kToleranceDeg; }),
                  "3.39: no mark for the hit from " + std::to_string(want) + " deg");
    }
    st.set_attached_world(nullptr);
}

} // namespace

// 3.39 A mark at the edge of the picture shows for one second where a bite, a dart or a blast came from
void hits_show_where_they_came_from() {
    bites();
    darts();
    blasts();

    // Harm without a place gets none
    FpsControllerState cold{};
    InfiniteWorldStreamer st(seed128_from_u64(42ull, 0ull), 1u, 0u, 320u);
    st.apply_player_damage(cold, 10.0f, "Subterranean cold-water hypothermia");
    CHECK(cold.health_hp < 100.0f && drawn_marks(cold, Vec3Mm{}, 0.0f).empty());
}

bool rock_is_marked_overhead(const runtime::FpsControllerState& ctrl) {
    // At the top edge, wherever the player looks
    for (const float yaw : {0.0f, 1.0f, 2.5f, -2.0f}) {
        const auto marks = drawn_marks(ctrl, Vec3Mm{}, yaw);
        if (marks.size() != 1u || std::fabs(marks[0].x - 640.0) > 1.0 || marks[0].y > 180.0) return false;
    }
    return true;
}

} // namespace islwe::tests
#endif // !ISLWE_HEADLESS_ONLY
