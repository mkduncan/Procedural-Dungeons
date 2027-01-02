#include "scripted_walk.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <utility>

// `--walk-home`: what somebody can do whose lamp is out. From places 60 m and more from a lit room the player of the
// walk puts out the lamp and goes back to that room with two flares. It sets a foot only where it has seen the floor:
// by the light of things, by a flare, or by the sparks that the hammer strikes from rock.
namespace islwe::game {
namespace {

constexpr double kLitRoomMlx = 300.0; // So bright it is where somebody stands who is in a lit room
constexpr double kSeenMlx = 10.0;     // So much light on a floor is enough for an eye that is used to the dark
constexpr double kFromM = 60.0, kToM = 120.0;
constexpr std::int64_t kAtMost = 6'000; // Steps: five minutes

} // namespace

// What falls on a place, from all that shines and is in sight of it
double ScriptedWalk::light_mlx(runtime::InfiniteWorldStreamer& streamer, Vec3Mm at) {
    double sum = 0.0;
    for (const auto& l : streamer.light_sources()) {
        const double far =
            std::max(0.2, std::hypot(static_cast<double>(l.at_mm.x - at.x), static_cast<double>(l.at_mm.y - at.y),
                                     static_cast<double>(l.at_mm.z - at.z)) *
                              0.001);
        const double reach = static_cast<double>(l.shine.reach_m);
        if (far >= reach || !in_sight(streamer, l.at_mm, at)) continue;
        const double window = 1.0 - std::pow(far / reach, 4.0);
        sum += 1000.0 * static_cast<double>(l.shine.candela) * window * window / (far * far);
    }
    return sum;
}

// Keeps in mind where it was light, and turns back from a place that is far enough from there
void ScriptedWalk::maybe_go_home(runtime::InfiniteWorldStreamer& streamer, Vec3Mm feet, PlayState& st) {
    if (step_ % 20 != 7 || !st.fps_ctrl.grounded) return;
    const Vec3Mm body{feet.x, feet.y + 1'000, feet.z};
    const bool known = std::ranges::any_of(lit_places_, [&](Vec3Mm p) { return flat_m(p, feet) < 6.0; });
    const double here = light_mlx(streamer, body);
    if (here >= kLitRoomMlx) {
        if (!known) lit_places_.push_back(feet);
        return;
    }
    if (here > kSeenMlx) return;
    for (const auto& w : ways_home_)
        if (flat_m(w.from, feet) < 20.0) return;
    std::size_t asked = 0;
    for (auto it = lit_places_.rbegin(); it != lit_places_.rend() && asked < 4u; ++it) {
        const double far = flat_m(*it, feet);
        if (far < 0.4 * kFromM || far > kFromM) continue;
        ++asked;
        navigation::WalkQuery q;
        q.start_mm = feet;
        q.goal_mm = *it;
        q.gate_open = [&streamer](ChunkCoord3D, Vec3Mm under) {
            return streamer.eval_collision_sdf_mm({under.x, under.y + 900, under.z}) > 200;
        };
        auto way = streamer.walk_mesh().find_way(q);
        if (!way.found || way.feet_mm.size() < 2u) continue;
        double length = 0.0;
        for (std::size_t i = 1; i < way.feet_mm.size(); ++i)
            length += flat_m(way.feet_mm[i - 1u], way.feet_mm[i]);
        if (length < kFromM || length > kToM) continue;
        WayHome home;
        home.from = feet;
        home.to = *it;
        home.length_m = length;
        home_ = std::move(home);
        way_ = std::move(way.feet_mm);
        at_ = 1;
        goal_ = *it;
        lever_.reset();
        seen_ = feet;
        dig_left_ = use_left_ = look_left_ = 0;
        stuck_ = 0;
        flares_before_ = st.fps_ctrl.flare_count;
        st.fps_ctrl.flare_count = 2u;
        return;
    }
}

void ScriptedWalk::end_way_home(PlayState& st, const std::string& how) {
    if (!home_) return;
    WayHome& home = *home_;
    home.ended = how;
    home.arrived = how == "arrived";
    std::printf("[walk] way home %zu: %.0f m from %lld %lld %lld, %s after %.0f s, %lld flares, %lld strikes, "
                "%lld steps that it did not see\n",
                ways_home_.size() + 1u, home.length_m, static_cast<long long>(home.from.x / 1000),
                static_cast<long long>(home.from.y / 1000), static_cast<long long>(home.from.z / 1000), how.c_str(),
                static_cast<double>(home.steps) * 0.05, static_cast<long long>(home.flares),
                static_cast<long long>(home.strikes), static_cast<long long>(home.blind_steps));
    std::cout << std::flush;
    ways_home_.push_back(std::move(home));
    home_.reset();
    way_.clear();
    goal_.reset();
    st.fps_ctrl.flare_count = flares_before_;
}

// Whether it may set a foot before the other. Where it may not, it makes light.
bool ScriptedWalk::feels_its_way(platform::InputState& in, const config::InputBindings& bind, float sens,
                                 runtime::InfiniteWorldStreamer& streamer, PlayState& st, Vec3Mm eye, Vec3Mm feet) {
    if (!home_) return true;
    WayHome& home = *home_;
    ++home.steps;
    if (flat_m(home.to, feet) < 1.5 && std::abs(home.to.y - feet.y) < 2'000) {
        end_way_home(st, "arrived");
        return false;
    }
    if (home.steps > kAtMost) {
        end_way_home(st, "too slow");
        return false;
    }
    // The floor along the way, as far as light falls on it
    const auto lit = [&](Vec3Mm p) {
        const Vec3Mm above{p.x, p.y + 250, p.z};
        return in_sight(streamer, eye, above) && light_mlx(streamer, above) >= kSeenMlx;
    };
    if (strike_wait_ > 0 || home.steps % 5 == 1) {
        Vec3Mm from = feet;
        double gone = 0.0;
        bool dark = false;
        for (std::size_t i = at_; i < way_.size() && gone < 12.0 && !dark; ++i) {
            const double part_m = flat_m(from, way_[i]);
            const auto parts = static_cast<std::int64_t>(part_m / 0.6) + 1;
            for (std::int64_t k = 1; k <= parts && !dark; ++k) {
                const Vec3Mm p{from.x + (way_[i].x - from.x) * k / parts, from.y + (way_[i].y - from.y) * k / parts,
                               from.z + (way_[i].z - from.z) * k / parts};
                const double ahead = gone + part_m * static_cast<double>(k) / static_cast<double>(parts);
                if (ahead <= 0.9 || flat_m(p, feet) < 0.8) continue; // It stands there
                if (!lit(p)) {
                    dark = true;
                    unseen_ = p;
                    unseen_ahead_ = ahead;
                } else if (ahead > seen_ahead_) {
                    seen_ = p;
                    seen_ahead_ = ahead;
                    strike_wait_ = 0;
                }
            }
            gone += part_m;
            from = way_[i];
        }
    }
    // What it has seen it remembers until it is there
    const double left = flat_m(seen_, feet);
    seen_ahead_ = std::min(seen_ahead_, left + 0.6);
    if (left > 0.7) return true;
    seen_ahead_ = 0.0;
    const Vec3Mm next = way_[std::min(at_, way_.size() - 1u)];
    const bool burning = std::ranges::any_of(streamer.light_sources(),
                                             [](const auto& l) { return l.shine.of == runtime::ShineOf::Flare; });
    if (strike_wait_ > 0) {
        --strike_wait_;
        turn(in, st, sens, yaw_towards(eye, next), throws_ ? 0.1f : -1.1f, 0.3f);
        if (strike_wait_ == 18) {
            in.keys[throws_ ? bind.key_flare : bind.key_hammer] =
                in.keys_pressed[throws_ ? bind.key_flare : bind.key_hammer] = true;
            ++(throws_ ? home.flares : home.strikes);
        }
        if (strike_wait_ == 0 && unseen_ahead_ > 0.0) {
            // That showed nothing of the floor. It feels for the next step with a foot.
            seen_ = unseen_;
            seen_ahead_ = unseen_ahead_;
            ++home.blind_steps;
        }
        return false;
    }
    throws_ = !burning && st.fps_ctrl.flare_count > 0u;
    strike_wait_ = throws_ ? 40 : 26; // It turns, throws or strikes, and looks
    return false;
}

JsonValue ScriptedWalk::ways_home_report() const {
    JsonValue all = JsonValue::array();
    for (const auto& w : ways_home_) {
        JsonValue j = JsonValue::object();
        j["from_m"] = JsonValue::array();
        for (const std::int64_t v : {w.from.x, w.from.y, w.from.z})
            j["from_m"].mutable_array().emplace_back(v / 1000);
        j["length_dm"] = static_cast<std::int64_t>(std::llround(w.length_m * 10.0));
        j["seconds"] = w.steps / 20;
        j["flares"] = w.flares;
        j["strikes"] = w.strikes;
        j["blind_steps"] = w.blind_steps;
        j["ended"] = w.ended;
        all.mutable_array().push_back(std::move(j));
    }
    return all;
}

} // namespace islwe::game
