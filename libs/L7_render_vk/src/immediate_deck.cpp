#include "islwe/ui/immediate_deck.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace islwe::ui {

void ImmediateDeck::begin_frame(render::HudCanvas* canvas, float mouse_x, float mouse_y, bool lmb_down,
                                bool lmb_pressed) {
    canvas_ = canvas;
    mx_ = mouse_x;
    my_ = mouse_y;
    lmb_down_ = lmb_down;
    lmb_pressed_ = lmb_pressed;
    next_id_ = 1u;
    if (!lmb_down_) active_id_ = 0u;
    same_line_next_ = false;
}

bool ImmediateDeck::point_in_rect(float x, float y, float w, float h) const noexcept {
    return mx_ >= x && mx_ <= x + w && my_ >= y && my_ <= y + h;
}

void ImmediateDeck::begin_panel(std::string_view title, float x, float y, float w, float h) {
    panel_x_ = x;
    panel_y_ = y;
    panel_w_ = w;
    panel_h_ = h;
    cur_x_ = x + 12.0f;
    cur_y_ = y + 32.0f;
    same_line_next_ = false;
    if (!canvas_) return;
    canvas_->add_rect(x, y, w, h, 0.05f, 0.07f, 0.10f, 0.86f);
    canvas_->add_rect(x, y, w, 24.0f, 0.11f, 0.16f, 0.24f, 0.94f);
    canvas_->add_rect_outline(x, y, w, h, 1.5f, 0.30f, 0.45f, 0.62f, 0.90f);
    canvas_->add_text(x + 10.0f, y + 4.0f, 1.25f, title, 0.94f, 0.96f, 1.0f, 1.0f);
}

void ImmediateDeck::end_panel() {
    same_line_next_ = false;
}

void ImmediateDeck::same_line(float spacing) {
    same_line_next_ = true;
    same_line_spacing_ = spacing;
}

int ImmediateDeck::tab_bar(const std::vector<std::string_view>& tabs, int active_tab) {
    int selected = active_tab;
    if (!canvas_ || tabs.empty()) return selected;
    const float tw = (panel_w_ - 24.0f) / static_cast<float>(tabs.size());
    const float y = cur_y_;
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        const float x = panel_x_ + 12.0f + static_cast<float>(i) * tw;
        const bool hov = point_in_rect(x, y, tw - 3.0f, 24.0f);
        const bool is_sel = (static_cast<int>(i) == selected);
        if (hov && lmb_pressed_) selected = static_cast<int>(i);
        const float bg = is_sel ? 0.28f : (hov ? 0.20f : 0.12f);
        canvas_->add_rect(x, y, tw - 3.0f, 24.0f, bg * 0.7f, bg, bg * 1.35f, 0.95f);
        canvas_->add_rect_outline(x, y, tw - 3.0f, 24.0f, 1.0f, 0.35f, 0.55f, 0.75f, 0.85f);
        canvas_->add_text(x + 6.0f, y + 5.0f, 1.0f, tabs[i], 0.95f, 0.97f, 1.0f, 1.0f);
    }
    cur_y_ += 30.0f;
    cur_x_ = panel_x_ + 12.0f;
    same_line_next_ = false;
    return selected;
}

bool ImmediateDeck::button(std::string_view label, float w, float h) {
    const std::uint32_t id = next_id_++;
    float x = same_line_next_ ? (last_x_ + last_w_ + same_line_spacing_) : (panel_x_ + 12.0f);
    float y = same_line_next_ ? last_y_ : cur_y_;
    same_line_next_ = false;

    const bool hov = point_in_rect(x, y, w, h);
    const bool clicked = hov && lmb_pressed_;
    if (clicked) active_id_ = id;
    if (canvas_) {
        const float k = (active_id_ == id) ? 0.36f : (hov ? 0.26f : 0.16f);
        canvas_->add_rect(x, y, w, h, k * 0.8f, k * 1.1f, k * 1.5f, 0.95f);
        canvas_->add_rect_outline(x, y, w, h, 1.0f, 0.40f, 0.62f, 0.82f, 0.90f);
        canvas_->add_text(x + 6.0f, y + 5.0f, 1.0f, label, 0.96f, 0.97f, 1.0f, 1.0f);
    }
    last_x_ = x;
    last_y_ = y;
    last_w_ = w;
    last_h_ = h;
    cur_y_ = std::max(cur_y_, y + h + 6.0f);
    return clicked;
}

bool ImmediateDeck::checkbox(std::string_view label, bool& value) {
    (void)next_id_++;
    float x = same_line_next_ ? (last_x_ + last_w_ + same_line_spacing_) : (panel_x_ + 12.0f);
    float y = same_line_next_ ? last_y_ : cur_y_;
    same_line_next_ = false;
    const float w = 18.0f + static_cast<float>(label.size()) * 8.0f + 12.0f;
    const float h = 20.0f;
    const bool clicked = point_in_rect(x, y, w, h) && lmb_pressed_;
    if (clicked) value = !value;
    if (canvas_) {
        canvas_->add_rect(x, y + 2.0f, 16.0f, 16.0f, 0.10f, 0.14f, 0.20f, 0.95f);
        canvas_->add_rect_outline(x, y + 2.0f, 16.0f, 16.0f, 1.0f, 0.45f, 0.68f, 0.86f, 0.90f);
        if (value) {
            canvas_->add_rect(x + 3.0f, y + 5.0f, 10.0f, 10.0f, 0.25f, 0.85f, 0.62f, 1.0f);
        }
        canvas_->add_text(x + 22.0f, y + 3.0f, 1.0f, label, 0.92f, 0.94f, 0.97f, 1.0f);
    }
    last_x_ = x;
    last_y_ = y;
    last_w_ = w;
    last_h_ = h;
    cur_y_ = std::max(cur_y_, y + h + 6.0f);
    return clicked;
}

bool ImmediateDeck::slider_float(std::string_view label, float& value, float min_v, float max_v, float width) {
    const std::uint32_t id = next_id_++;
    const float x = panel_x_ + 12.0f;
    const float y = cur_y_;
    const float h = 20.0f;
    bool changed = false;
    if (point_in_rect(x, y, width, h) && lmb_pressed_) active_id_ = id;
    if (active_id_ == id && lmb_down_) {
        const float t = std::clamp((mx_ - x) / std::max(width, 1.0f), 0.0f, 1.0f);
        const float nv = min_v + t * (max_v - min_v);
        if (nv != value) {
            value = nv;
            changed = true;
        }
    }
    const float frac = (max_v > min_v) ? std::clamp((value - min_v) / (max_v - min_v), 0.0f, 1.0f) : 0.0f;
    if (canvas_) {
        canvas_->add_rect(x, y, width, h, 0.09f, 0.12f, 0.18f, 0.95f);
        canvas_->add_rect(x, y, width * frac, h, 0.24f, 0.52f, 0.78f, 0.92f);
        canvas_->add_rect_outline(x, y, width, h, 1.0f, 0.36f, 0.56f, 0.74f, 0.90f);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%.*s: %.2f", static_cast<int>(label.size()), label.data(), value);
        canvas_->add_text(x + 6.0f, y + 3.0f, 1.0f, buf, 0.95f, 0.97f, 1.0f, 1.0f);
    }
    last_x_ = x;
    last_y_ = y;
    last_w_ = width;
    last_h_ = h;
    cur_y_ += h + 6.0f;
    return changed;
}

bool ImmediateDeck::slider_int(std::string_view label, int& value, int min_v, int max_v, float width) {
    float fv = static_cast<float>(value);
    const bool ch = slider_float(label, fv, static_cast<float>(min_v), static_cast<float>(max_v), width);
    const int iv = std::clamp(static_cast<int>(std::llround(fv)), min_v, max_v);
    if (iv != value) {
        value = iv;
        return true;
    }
    return ch;
}

bool ImmediateDeck::combo_cycle(std::string_view label, int& index, const std::vector<std::string_view>& items) {
    if (items.empty()) return false;
    const int safe = std::clamp(index, 0, static_cast<int>(items.size()) - 1);
    std::string cap = std::string(label) + ": " + std::string(items[static_cast<std::size_t>(safe)]);
    if (button(cap, panel_w_ - 24.0f, 24.0f)) {
        index = (safe + 1) % static_cast<int>(items.size());
        return true;
    }
    return false;
}

void ImmediateDeck::text_line(std::string_view text, float r, float g, float b) {
    if (canvas_) {
        canvas_->add_text(panel_x_ + 12.0f, cur_y_, 1.0f, text, r, g, b, 1.0f);
    }
    cur_y_ += 17.0f;
}

void ImmediateDeck::plot_lines(std::string_view label, const std::vector<float>& samples, float w, float h, float r,
                               float g, float b) {
    const float x = panel_x_ + 12.0f;
    const float y = cur_y_;
    if (canvas_) {
        canvas_->add_rect(x, y, w, h, 0.04f, 0.06f, 0.09f, 0.94f);
        canvas_->add_rect_outline(x, y, w, h, 1.0f, 0.28f, 0.44f, 0.62f, 0.85f);
        canvas_->add_line(x, y + h * 0.5f, x + w, y + h * 0.5f, 1.0f, 0.20f, 0.26f, 0.34f, 0.70f);
        if (samples.size() >= 2u) {
            const std::size_t step = std::max<std::size_t>(1u, samples.size() / 128u);
            float prev_x = x;
            float prev_y = y + h * 0.5f - std::clamp(samples[0], -1.0f, 1.0f) * (h * 0.45f);
            for (std::size_t i = step; i < samples.size(); i += step) {
                const float nx = x + w * (static_cast<float>(i) / static_cast<float>(samples.size() - 1u));
                const float ny = y + h * 0.5f - std::clamp(samples[i], -1.0f, 1.0f) * (h * 0.45f);
                canvas_->add_line(prev_x, prev_y, nx, ny, 1.5f, r, g, b, 0.95f);
                prev_x = nx;
                prev_y = ny;
            }
        }
        canvas_->add_text(x + 6.0f, y + 4.0f, 1.0f, label, 0.86f, 0.90f, 0.96f, 0.95f);
    }
    cur_y_ += h + 8.0f;
}

} // namespace islwe::ui
