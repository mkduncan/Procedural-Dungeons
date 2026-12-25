#pragma once

#include "islwe/render/hud_canvas.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace islwe::game {

struct FrameTimeOverlaySnapshot {
    std::uint64_t total_frames{0u};
    std::size_t window_frames{0u};
    std::uint64_t p50_us{0u};
    std::uint64_t p99_us{0u};
    std::uint64_t max_us{0u};
    double last_ms{0.0};
    double p50_ms{0.0};
    double p99_ms{0.0};
    double max_ms{0.0};
    double fps{0.0}; // Frames in the window / their total time
};

struct FrameTimeOverlayText {
    std::string line1;
    std::string line2;
};

class FrameTimeOverlayTracker {
public:
    static constexpr std::size_t kWindowFrames = 600u;
    static constexpr std::size_t kSparklineSamples = 120u;
    static constexpr std::uint64_t kTextRefreshUs = 500'000u;

    void reset() noexcept;
    void record_frame_us(std::uint64_t frame_us) noexcept;

    [[nodiscard]] FrameTimeOverlaySnapshot snapshot() const;
    // The figures on the screen. They change twice a second, so that they can be read.
    [[nodiscard]] const FrameTimeOverlaySnapshot& displayed() const noexcept { return displayed_; }
    [[nodiscard]] std::size_t copy_recent_us(std::uint64_t* out, std::size_t max_count) const noexcept;

    [[nodiscard]] std::uint64_t total_frames() const noexcept { return total_frames_; }
    [[nodiscard]] std::size_t window_count() const noexcept { return window_count_; }

private:
    std::array<std::uint64_t, kWindowFrames> ring_{};
    std::size_t write_idx_{0u};
    std::size_t window_count_{0u};
    std::uint64_t total_frames_{0u};
    std::uint64_t last_us_{0u};
    std::uint64_t since_refresh_us_{0u};
    FrameTimeOverlaySnapshot displayed_{};
};

[[nodiscard]] FrameTimeOverlayText format_frame_time_overlay_text(const FrameTimeOverlaySnapshot& snap,
                                                                  std::uint8_t hide_key);

void draw_frame_time_overlay(render::HudCanvas& hud, std::uint32_t width, std::uint32_t height, float ui_scale,
                             float top_y, const FrameTimeOverlayTracker& tracker, std::uint8_t hide_key);

} // namespace islwe::game
