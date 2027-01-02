#include "scripted_walk.hpp"

#include "islwe/core/types.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>
#include <thread>
#include <utility>

// What the player of `--walk` does. What is counted stands in scripted_walk_figures.cpp.
namespace islwe::game {
namespace {

constexpr std::uint64_t kStepUs = 50'000u;
constexpr float kTurn = 0.157f; // 180 degrees in a second
constexpr float kPi = std::numbers::pi_v<float>;

[[nodiscard]] float yaw_to(Vec3Mm from, Vec3Mm to) noexcept {
    return static_cast<float>(math::atan2_q16(to.x - from.x, from.z - to.z)) * (1.0f / 65536.0f);
}

[[nodiscard]] float wrapped(float a) noexcept {
    while (a > kPi)
        a -= 2.0f * kPi;
    while (a < -kPi)
        a += 2.0f * kPi;
    return a;
}

} // namespace

std::optional<WalkFault> parse_walk_fault(std::string_view name) noexcept {
    constexpr std::array<std::pair<std::string_view, WalkFault>, 9> kFaults{
        {{"none", WalkFault::None},
         {"turned-bodies", WalkFault::TurnedBodies},
         {"missing-chunk", WalkFault::MissingChunk},
         {"weak-roofs", WalkFault::WeakRoofs},
         {"stone-in-air", WalkFault::StoneInAir},
         {"paper-wall", WalkFault::PaperWall},
         {"undrawn-wall", WalkFault::UndrawnWall},
         {"jumping-bodies", WalkFault::JumpingBodies},
         {"light-in-air", WalkFault::LightInAir}}};
    for (const auto& [n, fault] : kFaults)
        if (n == name) return fault;
    return std::nullopt;
}

ScriptedWalk::ScriptedWalk(WalkOptions options) : options_(std::move(options)) {
    std::error_code ec;
    if (!options_.out_dir.empty()) std::filesystem::create_directories(options_.out_dir, ec);
}

ScriptedWalk::Cell ScriptedWalk::cell_of(Vec3Mm p) noexcept {
    return {floor_div(p.x, 8'192LL), floor_div(p.y, 4'096LL), floor_div(p.z, 8'192LL)};
}

void ScriptedWalk::took(std::uint64_t us, std::uint64_t check_us) {
    took_us_.resize(static_cast<std::size_t>(step_ / kStepsOfFiveMinutes) + 1u);
    took_us_.back()[0] += us - check_us;
    took_us_.back()[1] += check_us;
}

void ScriptedWalk::keep_pace() {
    const std::uint64_t now = platform::Platform::monotonic_time_us();
    if (start_us_ == 0u) start_us_ = due_us_ = now;
    if (!paced()) return;
    if (now < due_us_) std::this_thread::sleep_for(std::chrono::microseconds(due_us_ - now));
    // Time that was lost is not made up for: no step comes sooner than a player would have it.
    due_us_ = std::max(now, due_us_) + kStepUs;
}

float ScriptedWalk::yaw_towards(Vec3Mm from, Vec3Mm to) noexcept {
    return yaw_to(from, to);
}

void ScriptedWalk::turn(platform::InputState& in, const PlayState& st, float mouse_sens, float yaw, float pitch,
                        float most) {
    const float dyaw = std::clamp(wrapped(yaw - st.yaw), -most, most);
    const float dpitch = std::clamp(pitch - st.pitch, -0.6f * most, 0.6f * most);
    in.raw_mouse_dx = dyaw / mouse_sens;
    in.raw_mouse_dy = -dpitch / mouse_sens;
}

// What is at hand and of use: people to speak with, who also give oil, plants to press it from, and flasks of it
bool ScriptedWalk::use_what_is_near(const std::vector<runtime::WorldInteractiveEntity>& around, Vec3Mm eye, Vec3Mm feet,
                                    const PlayState& st) {
    double nearest = 2.6;
    bool found = false;
    for (const auto& e : around) {
        const bool person = e.kind == runtime::InteractiveKind::NpcExplorer;
        if (!e.active || (!person && !gives_oil(e.kind))) continue;
        if (!person && st.fps_ctrl.lamp_oil > 75.0f) continue;
        const double away = flat_m(e.pos_mm, eye);
        if (away >= nearest || std::abs(e.pos_mm.y - feet.y) > 1'500 || used_.contains({e.id, e.twin})) continue;
        nearest = away;
        use_ = {e.id, e.twin};
        use_at_ = {e.pos_mm.x, e.pos_mm.y + e.half_h_mm, e.pos_mm.z};
        found = true;
    }
    return found;
}

// By a place that it did not get out of before
bool ScriptedWalk::goes_through_a_trap(const std::vector<Vec3Mm>& way) const {
    for (const Vec3Mm& trap : traps_) {
        if (flat_m(way.front(), trap) < 3.0) continue;
        for (std::size_t i = 1; i < way.size(); ++i) {
            const Vec3Mm a = way[i - 1u], b = way[i];
            const auto steps = static_cast<std::int64_t>(flat_m(a, b)) + 1;
            for (std::int64_t k = 0; k <= steps; ++k) {
                const Vec3Mm p{a.x + (b.x - a.x) * k / steps, a.y + (b.y - a.y) * k / steps,
                               a.z + (b.z - a.z) * k / steps};
                if (flat_m(p, trap) < 2.0 && std::abs(p.y - trap.y) < 2'000) return true;
            }
        }
    }
    return false;
}

// To the nearest place where it has not been, sooner to one in a chunk that it does not know and farther from the start
void ScriptedWalk::plan_way(runtime::InfiniteWorldStreamer& streamer, Vec3Mm feet, float lamp_oil) {
    way_.clear();
    at_ = 0;
    goal_.reset();
    lever_.reset();
    const auto& mesh = streamer.walk_mesh();
    struct Candidate {
        double cost{0.0};
        Vec3Mm feet{};
        std::optional<StableId> lever;
    };
    std::vector<Candidate> candidates;
    const double start_m = flat_m(feet, first_eye_);
    for (const ChunkCoord3D c : mesh.chunks()) {
        const auto* tile = mesh.tile(c);
        if (!tile) continue;
        std::optional<Candidate> best;
        for (const auto& p : tile->polygons) {
            if (p.area == navigation::WalkArea::None || p.gate || p.vertices < 3u) continue;
            std::int64_t x = 0, y = 0, z = 0;
            for (std::size_t i = 0; i < p.vertices; ++i) {
                const auto& v = tile->vertices[p.vertex[i]];
                x += std::int64_t{v.x} * 256;
                y += v.y_mm;
                z += std::int64_t{v.z} * 256;
            }
            const std::int64_t n = p.vertices;
            const Vec3Mm at{c.x * kChunkExtentMm + x / n, c.y * kChunkExtentMm + y / n, c.z * kChunkExtentMm + z / n};
            const double d = flat_m(at, feet);
            if (d < 3.0 || visited_.contains(cell_of(at)) || given_up_.contains(cell_of(at))) continue;
            const double cost = d + 2.0 * std::abs(static_cast<double>(at.y - feet.y)) * 0.001 -
                                0.5 * (flat_m(at, first_eye_) - start_m) + (chunks_seen_.contains(c) ? 45.0 : 0.0);
            if (!best || cost < best->cost) best = Candidate{cost, at, std::nullopt};
        }
        if (best) candidates.push_back(*best);
    }
    // A gate that is shut opens by its lever. That comes last, when no other way is left. Oil comes first, when it is
    // low.
    for (const auto& e : streamer.snapshot_entities()) {
        const double away = flat_m(e.pos_mm, feet);
        if (lamp_oil < 40.0f && e.active && (gives_oil(e.kind) || e.kind == runtime::InteractiveKind::NpcExplorer) &&
            away > 1.5 && away < 40.0 && !used_.contains({e.id, e.twin}) && !levers_tried_.contains(e.id))
            candidates.push_back({away - 60.0, e.pos_mm, e.id});
        if (e.kind != runtime::InteractiveKind::PortcullisLever || !e.active || e.toggled) continue;
        if (!levers_tried_.contains(e.id)) candidates.push_back({200.0 + flat_m(e.pos_mm, feet), e.pos_mm, e.id});
    }
    std::ranges::sort(candidates, [](const Candidate& a, const Candidate& b) {
        return std::tuple(a.cost, a.feet.x, a.feet.z, a.feet.y) < std::tuple(b.cost, b.feet.x, b.feet.z, b.feet.y);
    });
    navigation::WalkQuery q;
    q.start_mm = feet;
    q.gate_open = [&streamer](ChunkCoord3D, Vec3Mm under) {
        return streamer.eval_collision_sdf_mm({under.x, under.y + 900, under.z}) > 200;
    };
    std::size_t tries = 0;
    for (const auto& c : candidates) {
        if (++tries > 14u) break;
        q.goal_mm = c.feet;
        auto way = mesh.find_way(q);
        const bool at_lever = c.lever && !way.feet_mm.empty() && flat_m(way.feet_mm.back(), c.feet) < 2.0;
        if ((!way.found && !at_lever) || way.feet_mm.size() < 2u || goes_through_a_trap(way.feet_mm)) {
            if (c.lever) {
                levers_tried_.insert(*c.lever);
            } else {
                given_up_.insert(cell_of(c.feet));
            }
            continue;
        }
        way_ = std::move(way.feet_mm);
        at_ = 1;
        goal_ = c.feet;
        goal_since_ = step_;
        lever_ = c.lever;
        lost_ = 0;
        return;
    }
    ++lost_;
    if (lost_ % 20 == 0) given_up_.clear(); // More tiles have joined since
}

// The nearest wall around it, if it is in reach of the hammer
void ScriptedWalk::plan_dig(runtime::InfiniteWorldStreamer& streamer, Vec3Mm eye) {
    float nearest = 2.3f;
    for (int i = 0; i < 16; ++i) {
        const float a = static_cast<float>(i) * (kPi / 8.0f);
        for (float r = 0.5f; r < nearest; r += 0.15f) {
            const Vec3Mm p{eye.x + std::llround(static_cast<double>(r * std::sin(a)) * 1000.0), eye.y,
                           eye.z - std::llround(static_cast<double>(r * std::cos(a)) * 1000.0)};
            if (streamer.eval_world_sdf_global_mm(p) >= 0.0f) continue;
            nearest = r;
            dig_yaw_ = a;
            dig_left_ = 46;
        }
    }
}

// How low it has to go at a place: 0 stands, 1 crouches, 2 crawls
int ScriptedWalk::stance_at(const navigation::WalkMesh& mesh, Vec3Mm feet) {
    const auto place = mesh.find_place(feet, 300, 900, 900);
    if (!place) return 0;
    const auto area = mesh.tile(place->chunk)->polygons[place->polygon].area;
    return area == navigation::WalkArea::Crawl ? 2 : (area == navigation::WalkArea::Crouch ? 1 : 0);
}

void ScriptedWalk::steer(platform::InputState& in, const world::World& w, runtime::InfiniteWorldStreamer& streamer,
                         PlayState& st) {
    const auto& bind = w.Omega.rules.presentation.bindings;
    in.keys.fill(false);
    in.keys_pressed.fill(false);
    in.raw_mouse_dx = in.raw_mouse_dy = 0.0f;
    in.mouse_captured = true;
    wants_forward_ = false;
    const float sens = 0.0020f * (static_cast<float>(bind.mouse_sensitivity_q8) / 256.0f);
    const auto press = [&](std::size_t key) { in.keys[key] = in.keys_pressed[key] = true; };

    const Vec3Mm eye = player_mm(streamer, st);
    const Vec3Mm feet = feet_of(eye, st);
    if (step_ == 0) first_eye_ = last_eye_ = stuck_from_ = second_ago_ = eye;
    if (st.fps_ctrl.is_dead) {
        if (step_ % 40 == 0) press(bind.key_jump);
        if (home_) end_way_home(st, "died");
        way_.clear();
        goal_.reset();
        return;
    }
    // It may move and still not get on, as between two crystals. After half a minute it gives up its goal, then it
    // jumps and digs, and after a minute and a half it goes back to its checkpoint, as a player does who gives up.
    if (step_ % 200 == 0) {
        const bool there = flat_m(eye, confined_at_) < 1.5 && std::abs(eye.y - confined_at_.y) < 1'500;
        confined_ = there ? confined_ + 1 : 0;
        if (!there) confined_at_ = eye;
        if (confined_ == 3 && goal_) {
            given_up_.insert(cell_of(*goal_));
            ++goals_given_up_;
            way_.clear();
        } else if (confined_ == 9) {
            note("does not get out", eye, "a minute and a half within two steps, with jumps and digs");
            traps_.push_back(feet);
            confined_ = 0;
            way_.clear();
            goal_.reset();
            dig_left_ = use_left_ = look_left_ = 0;
            st.fps_ctrl.is_dead = was_dead_ = true;
            press(bind.key_jump);
            return;
        }
    }
    // For a few seconds in every two minutes it goes without light.
    const bool dark =
        options_.ways_home > 0u ? home_.has_value() : !paced() && step_ % 2'400 >= 1'200 && step_ % 2'400 < 1'300;
    if (st.fps_ctrl.lantern_lit == dark && step_ % 10 == 0) press(bind.key_lantern);
    visited_.insert(cell_of(feet));
    if (const ChunkCoord3D c = chunk_at(feet); chunks_seen_.insert(c).second)
        ++chunks_by_kind_[runtime::chunk_archetype_name(streamer.ensure_plan(c.x, c.y, c.z)->archetype)];

    // What comes too close is struck
    for (const auto& e : streamer.snapshot_entities()) {
        if (!e.active || e.kind != runtime::InteractiveKind::HostilePredator) continue;
        if (flat_m(e.pos_mm, eye) > 2.8 || std::abs(e.pos_mm.y - feet.y) > 2'500) continue;
        turn(in, st, sens, yaw_to(eye, e.pos_mm), -0.35f, 2.0f * kTurn);
        if (step_ % 12 == 0) press(bind.key_hammer);
        return;
    }
    if (dig_left_ > 0) {
        turn(in, st, sens, dig_yaw_, 0.0f, kTurn);
        if (--dig_left_ % 15 == 0 && std::fabs(wrapped(dig_yaw_ - st.yaw)) < 0.05f) {
            press(bind.key_excavate);
            last_dig_step_ = step_;
            dig_at_ = eye;
        }
        return;
    }
    if (use_left_ > 0) {
        const double away = std::max(flat_m(use_at_, eye), 0.2);
        turn(in, st, sens, yaw_to(eye, use_at_),
             std::clamp(static_cast<float>(std::atan2(static_cast<double>(use_at_.y - eye.y) * 0.001, away)), -1.2f,
                        1.2f),
             1.5f * kTurn);
        if (--use_left_ == 0) {
            press(bind.key_interact);
            used_.insert(use_);
            ++uses_;
        }
        return;
    }
    if (look_left_ > 0) {
        --look_left_;
        turn(in, st, sens, st.yaw + kTurn, 0.45f * std::sin(static_cast<float>(look_left_) * 0.31f), kTurn);
        return;
    }

    if (options_.ways_home > 0u && !home_) maybe_go_home(streamer, feet, st);
    if (!home_ && step_ % 10 == 3 && use_what_is_near(streamer.snapshot_entities(), eye, feet, st)) {
        use_left_ = 12;
        return;
    }
    if (!home_ && step_ % 100 == 50 && st.fps_ctrl.lamp_oil < 45.0f && st.fps_ctrl.collected_flora > 0u)
        press(bind.key_craft_2); // Oil made lights the lamp.

    // It falls and does not get lower: it hangs at the rock. It looks for a way out of that as a player does.
    hangs_ = !st.fps_ctrl.grounded && !st.fps_ctrl.swimming && flat_m(eye, last_steer_eye_) < 0.005 &&
                     std::abs(eye.y - last_steer_eye_.y) < 5
                 ? hangs_ + 1
                 : std::max<std::int64_t>(hangs_ - 4, 0);
    last_steer_eye_ = eye;
    if (hangs_ == 60) {
        ++hung_;
        note("hangs at the rock", eye, "falls, and does not get lower, for three seconds");
    }
    if (hangs_ >= 60 || confined_ >= 4) {
        way_.clear();
        turn(in, st, sens, static_cast<float>(step_ / 40 % 8) * 0.785f, 0.0f, kTurn);
        in.keys[bind.key_forward] = true;
        in.keys[bind.key_jump] = step_ % 40 > 20;
        if (step_ % 40 == 39) {
            press(bind.key_excavate);
            last_dig_step_ = step_;
            dig_at_ = eye;
        }
        return;
    }

    if (way_.empty()) {
        if (!st.fps_ctrl.grounded && !st.fps_ctrl.swimming && lost_ == 0 && step_ > 40) return; // First it lands
        if (home_) {
            navigation::WalkQuery q;
            q.start_mm = feet;
            q.goal_mm = home_->to;
            q.gate_open = [&streamer](ChunkCoord3D, Vec3Mm under) {
                return streamer.eval_collision_sdf_mm({under.x, under.y + 900, under.z}) > 200;
            };
            auto way = streamer.walk_mesh().find_way(q);
            if (!way.found || way.feet_mm.size() < 2u) {
                if (++home_->steps % 200 == 0) end_way_home(st, "no way found");
                return;
            }
            way_ = std::move(way.feet_mm);
            at_ = 1;
            goal_ = home_->to;
            seen_ = feet;
            seen_ahead_ = 0.0;
        } else {
            plan_way(streamer, feet, st.fps_ctrl.lamp_oil);
        }
        if (way_.empty()) {
            // No floor that it knows leads on. It walks, jumps and digs its way out.
            turn(in, st, sens, static_cast<float>(lost_ / 30 % 8) * 0.785f, 0.0f, kTurn);
            in.keys[bind.key_forward] = true;
            in.keys[bind.key_jump] = lost_ % 30 > 15;
            if (lost_ % 30 == 29) {
                press(bind.key_excavate);
                last_dig_step_ = step_;
                dig_at_ = eye;
            }
            return;
        }
    }

    while (at_ < way_.size() && flat_m(way_[at_], feet) < (at_ + 1u == way_.size() ? 0.8 : 0.45))
        ++at_;
    if (at_ >= way_.size()) {
        if (home_) {
            end_way_home(st, flat_m(home_->to, feet) < 2.5 ? "arrived" : "elsewhere");
        } else if (lever_) {
            levers_tried_.insert(*lever_);
            press(bind.key_interact);
            given_up_.clear(); // What lies behind the gate
        } else if (goal_) {
            visited_.insert(cell_of(*goal_));
            ++goals_;
            if (goals_ % 3 == 1) look_left_ = 40;
            if (goals_ % 5 == 2) press(bind.key_breadcrumb);
            if (paced() && digs_ < kDigs) plan_dig(streamer, eye);
        }
        way_.clear();
        return;
    }
    if (home_ && !feels_its_way(in, bind, sens, streamer, st, eye, feet)) return;
    const Vec3Mm next = way_[at_];
    const float yaw = yaw_to(eye, next);
    const float off = std::fabs(wrapped(yaw - st.yaw));
    const float pitch = std::clamp(static_cast<float>(next.y - feet.y) * 0.00015f, -0.35f, 0.35f) - 0.05f;

    int stance = 0;
    for (const double ahead : {0.0, 0.5, 1.0}) {
        const double part = std::min(1.0, ahead / std::max(flat_m(next, feet), 0.01));
        stance = std::max(stance, stance_at(streamer.walk_mesh(),
                                            {feet.x + std::llround(static_cast<double>(next.x - feet.x) * part), feet.y,
                                             feet.z + std::llround(static_cast<double>(next.z - feet.z) * part)}));
    }
    if (stance >= stance_ || stance_hold_ <= 0) {
        stance_ = stance;
        stance_hold_ = 8;
    } else {
        --stance_hold_;
    }
    in.keys[bind.key_crouch] = stance_ == 1;
    in.keys[bind.key_crawl] = stance_ == 2;

    // Where it does not get on it jumps, steps aside, and in the end gives up
    if (++since_looked_back_ >= 20) {
        stuck_ = flat_m(eye, stuck_from_) < 0.3 ? stuck_ + 1 : 0;
        stuck_from_ = eye;
        since_looked_back_ = 0;
    }
    if (stuck_ >= 5 && home_) {
        stuck_ = 0;
        way_.clear(); // It looks for another way there
        return;
    }
    // So long takes no way that it chooses. It moves and does not get there.
    const bool in_vain = !home_ && step_ - goal_since_ > 2'400;
    if ((stuck_ >= 5 || in_vain) && goal_) {
        given_up_.insert(cell_of(*goal_));
        ++goals_given_up_;
        note("gave up", eye, "on the way to a place " + std::to_string(std::llround(flat_m(*goal_, eye))) + " m off");
        stuck_ = 0;
        way_.clear();
        look_left_ = 10;
        return;
    }
    in.keys[bind.key_jump] = stuck_ == 1 || stuck_ == 4 || st.fps_ctrl.swimming;
    in.keys[bind.key_left] = stuck_ == 2;
    in.keys[bind.key_right] = stuck_ == 3;
    turn(in, st, sens, yaw, pitch, 1.5f * kTurn);
    if (off < 0.6f) {
        in.keys[bind.key_forward] = true;
        in.keys[bind.key_sprint] = step_ / 400 % 2 == 1 && stance_ == 0 && stuck_ == 0;
        wants_forward_ = off < 0.1f && stuck_ <= 1;
    }
}

} // namespace islwe::game
