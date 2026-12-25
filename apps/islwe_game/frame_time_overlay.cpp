#include "frame_time_overlay.hpp"

#include "game_settings.hpp"

#include <algorithm>
#include <cstdio>

namespace islwe::game {
namespace {

[[nodiscard]] std::uint64_t
nearest_rank_pct(const std::array<std::uint64_t, FrameTimeOverlayTracker::kWindowFrames>& sorted, std::size_t count,
                 std::size_t pct) noexcept {
    if (count == 0u) {
        return 0u;
    }
    const std::size_t rank = ((pct * count) + 99u) / 100u;
    const std::size_t idx = (rank > 0u) ? (rank - 1u) : 0u;
    return sorted[std::min(idx, count - 1u)];
}

} // namespace

void FrameTimeOverlayTracker::reset() noexcept {
    ring_.fill(0u);
    write_idx_ = 0u;
    window_count_ = 0u;
    total_frames_ = 0u;
    last_us_ = 0u;
    since_refresh_us_ = 0u;
    displayed_ = {};
}

void FrameTimeOverlayTracker::record_frame_us(std::uint64_t frame_us) noexcept {
    const std::uint64_t clamped_us = (frame_us > 0u) ? frame_us : 1u;
    ring_[write_idx_] = clamped_us;
    write_idx_ = (write_idx_ + 1u) % kWindowFrames;
    if (window_count_ < kWindowFrames) {
        ++window_count_;
    }
    ++total_frames_;
    last_us_ = clamped_us;
    since_refresh_us_ += clamped_us;
    if (total_frames_ == 1u || since_refresh_us_ >= kTextRefreshUs) {
        since_refresh_us_ = 0u;
        displayed_ = snapshot();
    }
}

FrameTimeOverlaySnapshot FrameTimeOverlayTracker::snapshot() const {
    FrameTimeOverlaySnapshot out{};
    out.total_frames = total_frames_;
    out.window_frames = window_count_;
    if (window_count_ == 0u) {
        return out;
    }

    std::array<std::uint64_t, kWindowFrames> sorted{};
    std::uint64_t sum_us = 0u;
    for (std::size_t i = 0u; i < window_count_; ++i) {
        sorted[i] = ring_[i];
        sum_us += ring_[i];
    }
    std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(window_count_));

    const std::uint64_t p50_us = nearest_rank_pct(sorted, window_count_, 50u);
    const std::uint64_t p99_us = nearest_rank_pct(sorted, window_count_, 99u);
    const std::uint64_t max_us = sorted[window_count_ - 1u];

    out.p50_us = p50_us;
    out.p99_us = p99_us;
    out.max_us = max_us;
    out.last_ms = static_cast<double>(last_us_) * 0.001;
    out.p50_ms = static_cast<double>(p50_us) * 0.001;
    out.p99_ms = static_cast<double>(p99_us) * 0.001;
    out.max_ms = static_cast<double>(max_us) * 0.001;
    out.fps = 1.0e6 * static_cast<double>(window_count_) / static_cast<double>(sum_us);
    return out;
}

std::size_t FrameTimeOverlayTracker::copy_recent_us(std::uint64_t* out, std::size_t max_count) const noexcept {
    if (out == nullptr || max_count == 0u || window_count_ == 0u) {
        return 0u;
    }
    const std::size_t n = std::min(max_count, window_count_);
    const std::size_t start_idx = (write_idx_ + kWindowFrames - n) % kWindowFrames;
    for (std::size_t i = 0u; i < n; ++i) {
        out[i] = ring_[(start_idx + i) % kWindowFrames];
    }
    return n;
}

FrameTimeOverlayText format_frame_time_overlay_text(const FrameTimeOverlaySnapshot& snap, std::uint8_t hide_key) {
    char buf1[160];
    std::snprintf(buf1, sizeof(buf1), "FRAME %.2fms | P50 %.2fms | P99 %.2fms | %.1f FPS", snap.last_ms, snap.p50_ms,
                  snap.p99_ms, snap.fps);
    char buf2[160];
    std::snprintf(buf2, sizeof(buf2), "MAX %.2fms (N=%zu) | [%s] HIDE", snap.max_ms, snap.window_frames,
                  format_vk_label(hide_key).c_str());
    return FrameTimeOverlayText{std::string(buf1), std::string(buf2)};
}

void draw_frame_time_overlay(render::HudCanvas& hud, std::uint32_t width, std::uint32_t height, float ui_scale,
                             float top_y, const FrameTimeOverlayTracker& tracker, std::uint8_t hide_key) {
    const float sc = std::clamp(ui_scale, 1.0f, 1.75f);
    const float vp_w = static_cast<float>(width > 0u ? width : 1u);
    const float vp_h = static_cast<float>(height > 0u ? height : 1u);
    const float pad_edge = 14.0f;
    const float panel_w = std::min(std::max(180.0f, vp_w - 2.0f * pad_edge), 420.0f * sc);
    const float chart_h = 28.0f * sc;
    const float panel_h = 46.0f * sc + chart_h + 10.0f * sc;
    const float x0 = std::max(pad_edge, vp_w - panel_w - pad_edge);
    const float max_y = std::max(12.0f, vp_h - panel_h - 12.0f);
    const float y0 = std::clamp(top_y, 12.0f, max_y);

    hud.add_rect(x0, y0, panel_w, panel_h, 0.03f, 0.05f, 0.09f, 0.90f);
    hud.add_rect_outline(x0, y0, panel_w, panel_h, 1.2f, 0.34f, 0.68f, 0.82f, 0.90f);

    const FrameTimeOverlayText txt = format_frame_time_overlay_text(tracker.displayed(), hide_key);

    const float text_x = x0 + 8.0f * sc;
    hud.add_text(text_x, y0 + 6.0f * sc, sc, txt.line1, 0.88f, 0.98f, 1.0f, 1.0f);
    hud.add_text(text_x, y0 + 25.0f * sc, sc, txt.line2, 0.74f, 0.86f, 0.94f, 0.96f);

    const float chart_x = x0 + 8.0f * sc;
    const float chart_y = y0 + 44.0f * sc;
    const float chart_w = std::max(40.0f, panel_w - 16.0f * sc);
    hud.add_rect(chart_x, chart_y, chart_w, chart_h, 0.01f, 0.02f, 0.04f, 0.88f);
    hud.add_rect_outline(chart_x, chart_y, chart_w, chart_h, 1.0f, 0.24f, 0.36f, 0.48f, 0.70f);

    // Reference ticks at 16.7 ms (60 Hz) and 33.3 ms (30 Hz) on a 0..66.7 ms vertical scale.
    constexpr float kChartMaxMs = 66.7f;
    const float y_16 = chart_y + chart_h * (1.0f - (16.7f / kChartMaxMs));
    const float y_33 = chart_y + chart_h * (1.0f - (33.3f / kChartMaxMs));
    hud.add_line(chart_x, y_16, chart_x + chart_w, y_16, 1.0f, 0.30f, 0.85f, 0.50f, 0.42f);
    hud.add_line(chart_x, y_33, chart_x + chart_w, y_33, 1.0f, 0.95f, 0.78f, 0.28f, 0.42f);

    std::array<std::uint64_t, FrameTimeOverlayTracker::kSparklineSamples> recent{};
    const std::size_t n = tracker.copy_recent_us(recent.data(), recent.size());
    if (n > 0u) {
        const float slot_w = chart_w / static_cast<float>(FrameTimeOverlayTracker::kSparklineSamples);
        const float bar_w = std::max(1.0f, slot_w - 0.5f);
        const std::size_t x_offset = FrameTimeOverlayTracker::kSparklineSamples - n;
        for (std::size_t i = 0u; i < n; ++i) {
            const float ms = static_cast<float>(recent[i]) * 0.001f;
            const float frac = std::clamp(ms / kChartMaxMs, 0.04f, 1.0f);
            const float bh = chart_h * frac;
            const float bx = chart_x + static_cast<float>(x_offset + i) * slot_w;
            const float by = chart_y + chart_h - bh;
            float cr = 0.24f;
            float cg = 0.90f;
            float cb = 0.52f;
            if (ms > 50.0f) {
                cr = 0.96f;
                cg = 0.30f;
                cb = 0.28f;
            } else if (ms > 25.0f) {
                cr = 0.98f;
                cg = 0.78f;
                cb = 0.24f;
            }
            hud.add_rect(bx, by, bar_w, bh, cr, cg, cb, 0.92f);
        }
    }
}

} // namespace islwe::game
