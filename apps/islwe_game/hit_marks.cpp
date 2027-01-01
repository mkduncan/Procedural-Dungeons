#include "hit_marks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>

namespace islwe::game {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

// A stroke of a mark, in pixels: outwards from its centre, and across to the right
struct Stroke {
    float out0, across0, out1, across1;
};

// All but the rock have the same head, which points to the source; what follows it tells them apart
constexpr std::array<Stroke, 4> kFangs{{{-4.0f, -16.0f, 12.0f, 0.0f},
                                        {12.0f, 0.0f, -4.0f, 16.0f},
                                        {-8.0f, -9.0f, -24.0f, -4.0f},
                                        {-8.0f, 9.0f, -24.0f, 4.0f}}};
constexpr std::array<Stroke, 6> kWaves{{{-4.0f, -16.0f, 12.0f, 0.0f},
                                        {12.0f, 0.0f, -4.0f, 16.0f},
                                        {-16.0f, -16.0f, 0.0f, 0.0f},
                                        {0.0f, 0.0f, -16.0f, 16.0f},
                                        {-28.0f, -16.0f, -12.0f, 0.0f},
                                        {-12.0f, 0.0f, -28.0f, 16.0f}}};
constexpr std::array<Stroke, 5> kArrow{{{-4.0f, -16.0f, 12.0f, 0.0f},
                                        {12.0f, 0.0f, -4.0f, 16.0f},
                                        {10.0f, 0.0f, -24.0f, 0.0f},
                                        {-20.0f, 0.0f, -28.0f, -7.0f},
                                        {-20.0f, 0.0f, -28.0f, 7.0f}}};
// A roof, and what comes down from it
constexpr std::array<Stroke, 7> kRoof{{{10.0f, -60.0f, 10.0f, 60.0f},
                                       {4.0f, -46.0f, -8.0f, -36.0f},
                                       {-8.0f, -36.0f, 4.0f, -26.0f},
                                       {4.0f, -10.0f, -8.0f, 0.0f},
                                       {-8.0f, 0.0f, 4.0f, 10.0f},
                                       {4.0f, 26.0f, -8.0f, 36.0f},
                                       {-8.0f, 36.0f, 4.0f, 46.0f}}};

[[nodiscard]] std::span<const Stroke> strokes_of(runtime::HitKind kind) noexcept {
    switch (kind) {
    case runtime::HitKind::Bite:
        return kFangs;
    case runtime::HitKind::Blast:
        return kWaves;
    case runtime::HitKind::Dart:
        return kArrow;
    case runtime::HitKind::FallingRock:
        return kRoof;
    }
    return kFangs;
}

} // namespace

float bearing_rad(Vec3Mm from_mm, Vec3Mm player_mm, float yaw) {
    const float dx = static_cast<float>(from_mm.x - player_mm.x);
    const float dz = static_cast<float>(from_mm.z - player_mm.z);
    return std::remainder(std::atan2(dx, -dz) - yaw, 2.0f * kPi);
}

std::string side_of(Vec3Mm from_mm, Vec3Mm player_mm, float yaw) {
    static constexpr std::array<const char*, 8> kSides = {
        "from the front", "from the front right",    "from the right", "from behind on the right",
        "from behind",    "from behind on the left", "from the left",  "from the front left"};
    const int eighth = static_cast<int>(std::lround(bearing_rad(from_mm, player_mm, yaw) / (kPi / 4.0f)));
    return kSides[static_cast<std::size_t>((eighth + 8) % 8)];
}

std::string new_hit_side(const runtime::FpsControllerState& ctrl, runtime::HitKind kind, Vec3Mm player_mm, float yaw) {
    for (const runtime::HitMark& mark : ctrl.hit_marks) {
        if (mark.source.kind == kind && mark.left_s >= runtime::HitMark::kShownS)
            return side_of(mark.source.from_mm, player_mm, yaw);
    }
    return {};
}

void draw_hit_marks(render::HudCanvas& hud, float ui_scale, const runtime::FpsControllerState& ctrl, Vec3Mm player_mm,
                    float yaw) {
    const float cx = hud.width() * 0.5f;
    const float cy = hud.height() * 0.5f;
    // Inside the bars at the top and the captions at the bottom
    const float roof_y = std::min(40.0f + 78.0f * ui_scale, cy - 80.0f);
    const float top = std::max(cy - roof_y - 48.0f * ui_scale, 60.0f);
    const float bottom = std::max(cy - 34.0f - 126.0f * ui_scale, 60.0f);
    const float side = cx - 34.0f * ui_scale;
    for (const runtime::HitMark& mark : ctrl.hit_marks) {
        if (mark.left_s <= 0.0f) continue;
        const bool overhead = mark.source.kind == runtime::HitKind::FallingRock;
        const float a = overhead ? 0.0f : bearing_rad(mark.source.from_mm, player_mm, yaw);
        const float ux = std::sin(a), uy = -std::cos(a);
        // Where the line from the middle of the picture to the source leaves the frame of the marks
        const float to_side = side / std::max(std::fabs(ux), 1e-4f);
        const float to_edge = (uy < 0.0f ? top : bottom) / std::max(std::fabs(uy), 1e-4f);
        const float reach = std::min(to_side, to_edge);
        const float mx = cx + ux * reach;
        const float my = overhead ? roof_y : cy + uy * reach;
        const float alpha = 0.45f + 0.55f * std::min(1.0f, mark.left_s * 3.0f);
        auto draw = [&](float thick, float r, float g, float b) {
            for (const Stroke& s : strokes_of(mark.source.kind)) {
                const float o0 = s.out0 * ui_scale, c0 = s.across0 * ui_scale;
                const float o1 = s.out1 * ui_scale, c1 = s.across1 * ui_scale;
                hud.add_line(mx + ux * o0 - uy * c0, my + uy * o0 + ux * c0, mx + ux * o1 - uy * c1,
                             my + uy * o1 + ux * c1, thick * ui_scale, r, g, b, alpha);
            }
        };
        draw(9.0f, 0.02f, 0.02f, 0.03f);
        draw(5.0f, 1.0f, 0.88f, 0.42f);
    }
}

} // namespace islwe::game
