#pragma once

#include "infinite_world.hpp"

#include "islwe/render/hud_canvas.hpp"

#include <string>

namespace islwe::game {

// Clockwise from straight ahead, from -pi to pi: a quarter turn is on the player's right
[[nodiscard]] float bearing_rad(Vec3Mm from_mm, Vec3Mm player_mm, float yaw);

// "from the left": where a place is
[[nodiscard]] std::string side_of(Vec3Mm from_mm, Vec3Mm player_mm, float yaw);

// The side of a hit of this kind that landed in this step, or nothing
[[nodiscard]] std::string new_hit_side(const runtime::FpsControllerState& ctrl, runtime::HitKind kind, Vec3Mm player_mm,
                                       float yaw);

// Marks at the edge of the picture that point to where the last second's hits came from. They turn with the view.
void draw_hit_marks(render::HudCanvas& hud, float ui_scale, const runtime::FpsControllerState& ctrl, Vec3Mm player_mm,
                    float yaw);

} // namespace islwe::game
