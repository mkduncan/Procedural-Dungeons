#include "game_settings.hpp"

#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <utility>

namespace islwe::game {

namespace {

struct RebindSlotInfo {
    const char* label;
    // clang-format off
    std::uint8_t config::InputBindings::*member;
    // clang-format on
};

constexpr std::array<RebindSlotInfo, 15> kRebindSlots{{
    {"Move Forward", &config::InputBindings::key_forward},
    {"Move Back", &config::InputBindings::key_back},
    {"Strafe Left", &config::InputBindings::key_left},
    {"Strafe Right", &config::InputBindings::key_right},
    {"Jump / Climb", &config::InputBindings::key_jump},
    {"Crouch", &config::InputBindings::key_crouch},
    {"Interact", &config::InputBindings::key_interact},
    {"Survey Hammer", &config::InputBindings::key_hammer},
    {"Excavate Rock", &config::InputBindings::key_excavate},
    {"Lantern Toggle", &config::InputBindings::key_lantern},
    {"Throw Flare", &config::InputBindings::key_flare},
    {"Chalk Blaze", &config::InputBindings::key_blaze},
    {"Breadcrumb", &config::InputBindings::key_breadcrumb},
    {"Return Beacon", &config::InputBindings::key_beacon},
    {"Frame Time Display", &config::InputBindings::key_frame_times},
}};

bool point_in_rect(float px, float py, float x, float y, float w, float h) noexcept {
    return px >= x && px <= (x + w) && py >= y && py <= (y + h);
}

} // namespace

std::string format_vk_label(std::uint8_t vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        return std::string(1u, static_cast<char>(vk));
    }
    switch (vk) {
    case 0x20:
        return "SPACE";
    case 0x10:
        return "SHIFT";
    case 0x11:
        return "CTRL";
    case 0x12:
        return "ALT";
    case 0x09:
        return "TAB";
    case 0x0D:
        return "ENTER";
    case 0x1B:
        return "ESC";
    case 0x08:
        return "BKSP";
    case 0xDB:
        return "[";
    case 0xDD:
        return "]";
    case 0x70:
        return "F1";
    case 0x71:
        return "F2";
    case 0x72:
        return "F3";
    case 0x73:
        return "F4";
    case 0x74:
        return "F5";
    case 0x75:
        return "F6";
    case 0x76:
        return "F7";
    case 0x77:
        return "F8";
    case 0x78:
        return "F9";
    case 0x79:
        return "F10";
    case 0x7A:
        return "F11";
    case 0x7B:
        return "F12";
    default: {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0x%02X", static_cast<unsigned>(vk));
        return buf;
    }
    }
}

std::string format_mouse_btn_label(std::uint8_t btn) {
    switch (btn) {
    case 1:
        return "LMB";
    case 2:
        return "RMB";
    case 3:
        return "MMB";
    default:
        return "NONE";
    }
}

bool is_mouse_button_down(const platform::InputState& in, std::uint8_t btn) noexcept {
    if (btn == 1u) return in.lmb_down;
    if (btn == 2u) return in.rmb_down;
    if (btn == 3u) return in.mmb_down;
    return false;
}

bool is_mouse_button_pressed(const platform::InputState& in, std::uint8_t btn) noexcept {
    if (btn == 1u) return in.lmb_pressed;
    if (btn == 2u) return in.rmb_pressed;
    if (btn == 3u) return in.mmb_pressed;
    return false;
}

platform::GamepadButtonMap make_gamepad_button_map(const config::InputBindings& b) noexcept {
    platform::GamepadButtonMap m{};
    m.south_vk = b.pad_btn_south;
    m.east_vk = b.pad_btn_east;
    m.west_vk = b.pad_btn_west;
    m.north_vk = b.pad_btn_north;
    m.rb_vk = b.pad_btn_rb;
    m.lb_vk = b.pad_btn_lb;
    m.rt_vk = b.pad_trigger_rt;
    m.lt_vk = b.pad_trigger_lt;
    return m;
}

std::uint8_t clamp_render_scale_pct(std::int64_t raw_pct) noexcept {
    if (raw_pct <= 0LL) return 0u;
    return static_cast<std::uint8_t>(std::clamp<std::int64_t>(raw_pct, 50LL, 100LL));
}

std::uint16_t render_scale_pct_to_q8(std::uint8_t pct, config::QualityTier fallback_tier) noexcept {
    if (pct == 0u) {
        return (fallback_tier == config::QualityTier::Low) ? 172u : 256u;
    }
    const std::uint8_t clamped = clamp_render_scale_pct(static_cast<std::int64_t>(pct));
    return static_cast<std::uint16_t>(
        std::clamp<std::uint32_t>((static_cast<std::uint32_t>(clamped) * 256u + 50u) / 100u, 128u, 256u));
}

std::uint8_t step_render_scale_pct(std::uint8_t current_pct, int delta) noexcept {
    const int cur = static_cast<int>(clamp_render_scale_pct(current_pct));
    int nxt = 0;
    if (delta < 0) {
        nxt = (cur == 0) ? 100 : ((cur <= 50) ? 0 : std::max(50, cur - 5));
    } else {
        nxt = (cur == 0) ? 50 : ((cur >= 100) ? 0 : std::min(100, cur + 5));
    }
    return static_cast<std::uint8_t>(nxt);
}

static std::string trim_gpu_pref(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1u);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1u);
    }
    if (sv.size() > 256u) sv = sv.substr(0u, 256u);
    return std::string(sv);
}

std::string format_gpu_choice_label(std::string_view preferred_gpu, const std::vector<std::string>& available_gpus) {
    std::string trimmed = trim_gpu_pref(preferred_gpu);
    if (trimmed.empty()) return "AUTO (BEST)";
    const bool missing = !available_gpus.empty() &&
                         std::find(available_gpus.begin(), available_gpus.end(), trimmed) == available_gpus.end();
    if (missing) {
        if (trimmed.size() > 18u) return trimmed.substr(0u, 15u) + "... (MISSING)";
        return trimmed + " (MISSING)";
    }
    if (trimmed.size() > 28u) return trimmed.substr(0u, 25u) + "...";
    return trimmed;
}

std::string cycle_preferred_gpu(std::string_view current, const std::vector<std::string>& available_gpus, int delta) {
    std::vector<std::string> opts;
    opts.emplace_back("");
    for (const auto& g : available_gpus) {
        const std::string tg = trim_gpu_pref(g);
        if (!tg.empty() && std::find(opts.begin(), opts.end(), tg) == opts.end()) {
            opts.push_back(tg);
        }
    }
    const std::string cur = trim_gpu_pref(current);
    if (!cur.empty() && std::find(opts.begin(), opts.end(), cur) == opts.end()) {
        opts.push_back(cur);
    }
    std::size_t idx = 0u;
    for (std::size_t i = 0u; i < opts.size(); ++i) {
        if (opts[i] == cur) {
            idx = i;
            break;
        }
    }
    const std::size_t n = opts.size();
    const std::size_t next = (delta < 0) ? ((idx + n - 1u) % n) : ((idx + 1u) % n);
    return opts[next];
}

void apply_user_settings_to_rules(const UserSettings& settings, config::RuleStack& rules) {
    config::apply_quality_tier(rules, settings.quality_tier);
    if (settings.render_scale_pct >= 50u && settings.render_scale_pct <= 100u) {
        rules.presentation.render_scale_q8 = render_scale_pct_to_q8(settings.render_scale_pct, settings.quality_tier);
    }
    rules.presentation.ui_scale_q8 = std::clamp<std::uint16_t>(settings.ui_scale_q8, 256u, 448u);
    if (config::is_supported_locale(settings.locale)) {
        rules.presentation.locale = settings.locale;
    }
    rules.presentation.flicker_cap_u16 = std::min<std::uint16_t>(settings.flicker_cap_u16, 5243u);
    rules.presentation.bindings = settings.bindings;
    rules.presentation_hash = config::compute_presentation_hash(rules);
}

void keep_own_settings(const UserSettings& before, UserSettings& settings) {
    if (settings.quality_tier != before.quality_tier ||
        settings.quality_tier_explicit != before.quality_tier_explicit) {
        settings.own.quality = OwnSettings::Quality{before.quality_tier, before.quality_tier_explicit};
    }
    if (settings.ui_scale_q8 != before.ui_scale_q8) settings.own.ui_scale_q8 = before.ui_scale_q8;
    if (settings.locale != before.locale) settings.own.locale = before.locale;
    if (settings.flicker_cap_u16 != before.flicker_cap_u16) settings.own.flicker_cap_u16 = before.flicker_cap_u16;
    if (settings.bindings != before.bindings) settings.own.bindings = before.bindings;
}

void apply_user_settings_to_mixer(const UserSettings& settings, audio::Mixer& mixer) noexcept {
    mixer.set_bus_gain(audio::BusId::Master, std::clamp(settings.master_vol, 0.0f, 1.0f));
    mixer.set_bus_gain(audio::BusId::Music, std::clamp(settings.music_vol, 0.0f, 1.0f));
    mixer.set_bus_gain(audio::BusId::Ambience, std::clamp(settings.ambience_vol, 0.0f, 1.0f));
    mixer.set_bus_gain(audio::BusId::Sfx, std::clamp(settings.sfx_vol, 0.0f, 1.0f));
    mixer.set_bus_gain(audio::BusId::Dialogue, std::clamp(settings.voice_vol, 0.0f, 1.0f));
}

bool load_user_settings(const std::filesystem::path& path, UserSettings& out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    std::string txt((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    auto parsed = parse_json(txt);
    if (!parsed || !parsed->is_object()) return false;
    const auto& obj = parsed->as_object();

    auto read_pct = [&](const char* key, float& dst) {
        if (auto it = obj.find(key); it != obj.end() && it->second.is_int()) {
            dst = std::clamp(static_cast<float>(it->second.as_int()) * 0.01f, 0.0f, 1.0f);
        }
    };
    read_pct("master_vol_pct", out.master_vol);
    read_pct("music_vol_pct", out.music_vol);
    read_pct("ambience_vol_pct", out.ambience_vol);
    read_pct("sfx_vol_pct", out.sfx_vol);
    read_pct("voice_vol_pct", out.voice_vol);

    if (auto it = obj.find("fov_deg"); it != obj.end() && it->second.is_int()) {
        out.fov_deg = std::clamp(static_cast<float>(it->second.as_int()), 55.0f, 105.0f);
    }
    if (auto it = obj.find("brightness_steps"); it != obj.end() && it->second.is_int()) {
        out.brightness_steps =
            static_cast<int>(std::clamp<std::int64_t>(it->second.as_int(), -kBrightnessSteps, kBrightnessSteps));
    }
    if (auto it = obj.find("fullscreen"); it != obj.end() && it->second.is_bool()) {
        out.fullscreen = it->second.as_bool();
    }
    if (auto it = obj.find("vsync"); it != obj.end() && it->second.is_bool()) {
        out.vsync = it->second.as_bool();
    }
    if (auto it = obj.find("controls_hint_seen"); it != obj.end() && it->second.is_bool()) {
        out.controls_hint_seen = it->second.as_bool();
    }
    if (auto it = obj.find("first_session_guide_step"); it != obj.end() && it->second.is_int()) {
        out.first_session_guide_step = static_cast<std::uint8_t>(std::clamp<std::int64_t>(it->second.as_int(), 0, 3));
    } else {
        // Settings of 3.3.1 and earlier: who has seen the controls hint has played before.
        out.first_session_guide_step = out.controls_hint_seen ? 3u : 0u;
    }
    if (auto it = obj.find("show_frame_times"); it != obj.end() && it->second.is_bool()) {
        out.show_frame_times = it->second.as_bool();
    }
    if (auto it = obj.find("quality_tier"); it != obj.end() && it->second.is_string()) {
        if (auto qt = config::parse_quality_tier(it->second.as_string())) {
            out.quality_tier = *qt;
        }
    }
    if (auto it = obj.find("quality_tier_explicit"); it != obj.end() && it->second.is_bool()) {
        out.quality_tier_explicit = it->second.as_bool();
    }
    if (auto it = obj.find("render_scale_pct"); it != obj.end() && it->second.is_int()) {
        out.render_scale_pct = clamp_render_scale_pct(it->second.as_int());
    }
    if (auto it = obj.find("preferred_gpu"); it != obj.end() && it->second.is_string()) {
        out.preferred_gpu = trim_gpu_pref(it->second.as_string());
    }
    if (auto it = obj.find("ui_scale_q8"); it != obj.end() && it->second.is_int()) {
        out.ui_scale_q8 = static_cast<std::uint16_t>(std::clamp<std::int64_t>(it->second.as_int(), 256, 448));
    }
    if (auto it = obj.find("locale");
        it != obj.end() && it->second.is_string() && config::is_supported_locale(it->second.as_string())) {
        out.locale = it->second.as_string();
    }
    if (auto it = obj.find("flicker_cap_u16"); it != obj.end() && it->second.is_int()) {
        out.flicker_cap_u16 = static_cast<std::uint16_t>(std::clamp<std::int64_t>(it->second.as_int(), 0, 5243));
    }
    std::int64_t schema_version = 1;
    if (auto it = obj.find("schema_version"); it != obj.end() && it->second.is_int()) {
        schema_version = it->second.as_int();
    }
    if (auto it = obj.find("bindings"); it != obj.end() && it->second.is_object()) {
        if (auto br = config::parse_input_bindings_json(it->second.to_canonical_json())) {
            out.bindings = *br;
            // Schema v1 saved mouse_sensitivity_q8 against the old 0.0032 rad/count base;
            // migrate customized values by x1.6 (8/5 rounded) while untouched defaults (256)
            // adopt the new 0.0020 rad/count default.
            if (schema_version < 2) {
                const auto& bobj = it->second.as_object();
                if (auto sit = bobj.find("mouse_sensitivity_q8"); sit != bobj.end() && sit->second.is_int()) {
                    if (out.bindings.mouse_sensitivity_q8 != 256u) {
                        const std::int64_t scaled =
                            (static_cast<std::int64_t>(out.bindings.mouse_sensitivity_q8) * 8LL + 2LL) / 5LL;
                        out.bindings.mouse_sensitivity_q8 =
                            static_cast<std::uint16_t>(std::clamp<std::int64_t>(scaled, 32LL, 1024LL));
                    }
                }
            }
        }
    }
    return true;
}

bool save_user_settings(const std::filesystem::path& path, const UserSettings& settings) {
    if (const auto parent = path.parent_path(); !parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
    }
    const OwnSettings& own = settings.own;
    const auto quality =
        own.quality.value_or(OwnSettings::Quality{settings.quality_tier, settings.quality_tier_explicit});
    JsonValue j = JsonValue::object();
    j["schema_version"] = 2;
    j["master_vol_pct"] = static_cast<std::int64_t>(std::llround(settings.master_vol * 100.0f));
    j["music_vol_pct"] = static_cast<std::int64_t>(std::llround(settings.music_vol * 100.0f));
    j["ambience_vol_pct"] = static_cast<std::int64_t>(std::llround(settings.ambience_vol * 100.0f));
    j["sfx_vol_pct"] = static_cast<std::int64_t>(std::llround(settings.sfx_vol * 100.0f));
    j["voice_vol_pct"] = static_cast<std::int64_t>(std::llround(settings.voice_vol * 100.0f));
    j["fov_deg"] = static_cast<std::int64_t>(std::llround(settings.fov_deg));
    j["brightness_steps"] = static_cast<std::int64_t>(settings.brightness_steps);
    j["fullscreen"] = settings.fullscreen;
    j["vsync"] = settings.vsync;
    j["controls_hint_seen"] = settings.controls_hint_seen;
    j["first_session_guide_step"] = static_cast<std::int64_t>(settings.first_session_guide_step);
    j["show_frame_times"] = settings.show_frame_times;
    j["quality_tier"] = std::string(config::quality_tier_name(quality.tier));
    j["quality_tier_explicit"] = quality.is_explicit;
    j["render_scale_pct"] = static_cast<std::int64_t>(clamp_render_scale_pct(settings.render_scale_pct));
    j["preferred_gpu"] = trim_gpu_pref(settings.preferred_gpu);
    j["ui_scale_q8"] = static_cast<std::int64_t>(own.ui_scale_q8.value_or(settings.ui_scale_q8));
    j["locale"] = own.locale.value_or(settings.locale);
    j["flicker_cap_u16"] = static_cast<std::int64_t>(own.flicker_cap_u16.value_or(settings.flicker_cap_u16));
    j["bindings"] = config::input_bindings_to_json(own.bindings.value_or(settings.bindings));

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    const std::string text = j.to_canonical_json() + "\n";
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    ofs.flush();
    return static_cast<bool>(ofs);
}

std::uint64_t random_seed() {
    std::random_device device;
    const std::uint64_t high = device(), low = device();
    return (high << 32u | low) % 1'000'000'000'000u;
}

std::string format_seed(const Seed128& seed) {
    std::uint64_t low = 0;
    for (std::size_t i = 16; i-- > 8;)
        low = low << 8u | seed[i];
    return seed == seed128_from_u64(0x1517E2026ull, low) ? std::to_string(low) : "0x" + hex_encode(seed);
}

namespace {

// Digits replace the seed that the system gave, and then go behind each other, in the order in which they were typed.
void type_seed(const platform::InputState& in, PauseMenuState& menu) {
    for (std::size_t i = 0; i < in.pressed_count; ++i) {
        const std::uint64_t key = in.pressed_in_order[i],
                            digit = key - (key < 0x60u ? '0' : 0x60u); // Or the number pad
        if (key != 0x08u && digit > 9u) continue;
        const std::uint64_t before = menu.new_seed_typed || key == 0x08u ? menu.new_seed : 0u;
        menu.new_seed_typed = true;
        if (key == 0x08u)
            menu.new_seed = before / 10u;
        else if (before <= (std::numeric_limits<std::uint64_t>::max() - digit) / 10u)
            menu.new_seed = before * 10u + digit;
    }
}

} // namespace

namespace {
// Three greys as the game shows them: what it shows in a dark corner, on a wall in the light of the lamp, and near it
void draw_brightness_marks(render::HudCanvas& hud, float x, float y, float sc, int steps) {
    const float size = 30.0f * sc;
    hud.add_rect(x, y, 15.0f * size, 1.8f * size, 0.0f, 0.0f, 0.0f, 1.0f);
    float at = x + 0.4f * size;
    for (const float light : {0.006f, 0.035f, 0.16f}) {
        const float shown = render::shown_value(light * std::exp2(static_cast<float>(steps) * 0.25f));
        hud.add_rect(at, y + 0.4f * size, size, size, shown, shown, shown, 1.0f);
        at += 1.6f * size;
    }
    hud.add_text(at, y + 0.65f * size, sc, "Turn until you can just see the left mark.", 0.56f, 0.60f, 0.64f, 1.0f);
}
} // namespace

void step_and_draw_pause_menu(render::HudCanvas& hud, std::uint32_t width, std::uint32_t height, float ui_sc,
                              const platform::InputState& in, UserSettings& settings, PauseMenuState& menu,
                              const std::filesystem::path& settings_path) {
    const float fw = static_cast<float>(width);
    const float fh = static_cast<float>(height);
    const float sc = std::clamp(ui_sc, 1.0f, 1.45f);

    // Dimmed modal backdrop
    hud.add_rect(0.0f, 0.0f, fw, fh, 0.02f, 0.03f, 0.05f, 0.70f);

    const float pw = std::min(fw - 36.0f, 620.0f * sc);
    const float ph = std::min(fh - 36.0f, 560.0f * sc);
    const float px = (fw - pw) * 0.5f;
    const float py = (fh - ph) * 0.5f;
    hud.add_rect(px, py, pw, ph, 0.04f, 0.06f, 0.10f, 0.95f);
    hud.add_rect_outline(px, py, pw, ph, 2.0f, 0.42f, 0.72f, 0.88f, 0.96f);

    const char* title =
        (menu.page == 0)
            ? (menu.main_menu ? "PROCEDURAL DUNGEONS" : "PROCEDURAL DUNGEONS — PAUSED")
            : ((menu.page == 1) ? "SETTINGS (SAVED TO USER CONFIG)"
                                : ((menu.page == 2) ? "CONTROLS & KEY REBINDING"
                                                    : ((menu.page == 3) ? "CHOOSE AN EXPEDITION" : "NEW EXPEDITION")));
    hud.add_text(px + 20.0f, py + 16.0f, 1.25f * sc, title, 0.96f, 0.92f, 0.72f, 1.0f);
    hud.add_rect(px + 16.0f, py + 44.0f * sc, pw - 32.0f, 2.0f, 0.34f, 0.58f, 0.72f, 0.75f);

    // Capture next key when actively rebinding a control slot
    if (menu.page == 2 && menu.rebind_slot >= 0 && menu.rebind_slot < static_cast<int>(kRebindSlots.size())) {
        if (in.keys_pressed[platform::Platform::kKeyEscape]) {
            menu.rebind_slot = -1;
            menu.status_banner = "Rebind cancelled.";
        } else {
            for (int vk = 8; vk < 255; ++vk) {
                if (vk == platform::Platform::kKeyEscape) continue;
                if (in.keys_pressed[static_cast<std::size_t>(vk)]) {
                    const auto member = kRebindSlots[static_cast<std::size_t>(menu.rebind_slot)].member;
                    settings.edit_bindings([&](auto& b) { b.*member = static_cast<std::uint8_t>(vk); });
                    menu.bindings_dirty = true;
                    menu.status_banner = std::string("Bound ") +
                                         kRebindSlots[static_cast<std::size_t>(menu.rebind_slot)].label + " -> [" +
                                         format_vk_label(static_cast<std::uint8_t>(vk)) + "]";
                    menu.rebind_slot = -1;
                    break;
                }
            }
        }
    }

    const bool mouse_moved =
        menu.mouse_pos_initialized && (in.mouse_x != menu.last_mouse_x || in.mouse_y != menu.last_mouse_y);
    menu.mouse_pos_initialized = true;
    menu.last_mouse_x = in.mouse_x;
    menu.last_mouse_y = in.mouse_y;

    // The main menu offers to continue only when there is something to continue.
    const int saved_rows = menu.main_menu && !menu.expeditions.empty() ? 1 : 0;
    const std::size_t expedition_rows = std::min(menu.expeditions.size(), PauseMenuState::kMaxExpeditionRows);
    int item_count = 0;
    switch (menu.page) {
    case 0:
        item_count = menu.main_menu ? 5 + 2 * saved_rows : 8;
        break;
    case 1:
        item_count = 17;
        break;
    case 2:
        item_count = static_cast<int>(kRebindSlots.size()) + 3;
        break;
    case PauseMenuState::kNewExpeditionPage:
        item_count = 4;
        break;
    default:
        item_count = static_cast<int>(expedition_rows) + 1;
        break;
    }
    const auto pushed = [](float axis, int& last) {
        const int now = axis > 0.5f ? 1 : (axis < -0.5f ? -1 : 0);
        return now == std::exchange(last, now) ? 0 : now;
    };
    const int stick_x = pushed(in.pad_lx, menu.last_stick_x), stick_y = pushed(in.pad_ly, menu.last_stick_y);
    if (menu.rebind_slot < 0) {
        if (in.keys_pressed[0x26] || stick_y > 0) menu.cursor = (menu.cursor + item_count - 1) % item_count;
        if (in.keys_pressed[0x28] || stick_y < 0) menu.cursor = (menu.cursor + 1) % item_count;
    }
    menu.cursor = std::clamp(menu.cursor, 0, item_count - 1);

    // In a low window with large text, the rows shrink until the whole list fits above the lines at the bottom.
    const float footer_h = (menu.page == 0                                                ? 122.0f
                            : menu.page == 3 && menu.expeditions.size() > expedition_rows ? 54.0f
                                                                                          : 30.0f) *
                           sc;
    const float full_row_h = (menu.page == 2 ? 23.0f : (menu.page == 1 ? 26.0f : 31.0f)) * sc;
    const float row_h = std::min(full_row_h, (ph - 56.0f * sc - footer_h) / static_cast<float>(item_count));
    const float row_sc = sc * row_h / full_row_h;
    const float list_x = px + 24.0f;
    const float list_w = pw - 48.0f;
    float cur_y = py + 56.0f * sc;

    auto draw_row = [&](int idx, std::string_view label, std::string_view value, bool& activate_out, int& delta_out) {
        activate_out = false;
        delta_out = 0;
        const bool hover = point_in_rect(in.mouse_x, in.mouse_y, list_x, cur_y, list_w, row_h - 3.0f);
        if (hover && (mouse_moved || in.lmb_pressed) && menu.rebind_slot < 0) menu.cursor = idx;
        const bool sel = (menu.cursor == idx);
        hud.add_rect(list_x, cur_y, list_w, row_h - 3.0f, sel ? 0.14f : 0.07f, sel ? 0.24f : 0.10f, sel ? 0.34f : 0.16f,
                     0.90f);
        if (sel) {
            hud.add_rect_outline(list_x, cur_y, list_w, row_h - 3.0f, 1.2f, 0.72f, 0.88f, 0.98f, 0.95f);
        }
        const float text_sc = (menu.page == 2 ? 0.88f : 1.00f) * row_sc;
        hud.add_text(list_x + 10.0f, cur_y + 5.0f * row_sc, text_sc, label, 0.92f, 0.95f, 0.98f, 1.0f);
        if (!value.empty()) {
            hud.add_text(list_x + list_w * 0.58f, cur_y + 5.0f * row_sc, text_sc, value, 0.98f, 0.86f, 0.48f, 1.0f);
        }
        if (menu.rebind_slot < 0) {
            if (hover && in.lmb_pressed) activate_out = true;
            if (sel && (in.keys_pressed[platform::Platform::kKeyEnter] || in.keys_pressed[0x20])) activate_out = true;
            if (sel && (in.keys_pressed[0x25] || stick_x < 0)) delta_out = -1;
            if (sel && (in.keys_pressed[0x27] || stick_x > 0)) delta_out = +1;
        }
        cur_y += row_h;
    };

    const auto brightness_row = [&](int idx) {
        bool act = false;
        int d = 0;
        char value[32];
        const int steps = settings.brightness_steps;
        std::snprintf(value, sizeof(value), steps == 0 ? "< 0 >" : "< %+.2f >", static_cast<double>(steps) * 0.25);
        draw_row(idx, "Brightness", value, act, d);
        if (!act && d == 0) return;
        const int next = steps + (d < 0 ? -1 : 1);
        settings.brightness_steps =
            act && next > kBrightnessSteps ? -kBrightnessSteps : std::clamp(next, -kBrightnessSteps, kBrightnessSteps);
        if (!save_user_settings(settings_path, settings)) menu.status_banner = "Failed to save settings.json";
    };

    if (menu.page == 0) {
        bool act = false;
        int d = 0;
        if (menu.main_menu) {
            int row = 0;
            if (saved_rows > 0) {
                draw_row(row++, "Continue", menu.expeditions.front().label + ", " + menu.expeditions.front().age, act,
                         d);
                if (act) {
                    menu.trigger_continue = true;
                    menu.continue_dir.clear();
                    menu.open = false;
                }
            }
            draw_row(row++, "New Expedition", "[NEW]", act, d);
            if (act) {
                menu.page = PauseMenuState::kNewExpeditionPage;
                menu.cursor = 0;
                menu.new_seed = random_seed();
                menu.new_seed_typed = false;
            }
            if (saved_rows > 0) {
                draw_row(row++, "Expeditions", std::to_string(menu.expeditions.size()), act, d);
                if (act) {
                    menu.page = 3;
                    menu.cursor = 0;
                }
            }
            draw_row(row++, "Settings (Video, Audio, Accessibility)", ">>", act, d);
            if (act) {
                menu.page = 1;
                menu.cursor = 0;
            }
            draw_row(row++, "Controls & Key Rebinding", ">>", act, d);
            if (act) {
                menu.page = 2;
                menu.cursor = 0;
                menu.rebind_slot = -1;
            }
            brightness_row(row++);
            draw_row(row++, "Leave", "[QUIT]", act, d);
            if (act) {
                (void)save_user_settings(settings_path, settings);
                menu.quit_requested = true;
            }
        } else {
            draw_row(0, "Resume Expedition", "[ESC]", act, d);
            if (act) menu.open = false;
            draw_row(1, "Continue Latest Save", "[LOAD]", act, d);
            if (act) {
                menu.trigger_continue = true;
                menu.continue_dir.clear();
                menu.open = false;
            }
            draw_row(2, "Quick-Save World (V3 Snapshot)", "[F5]", act, d);
            if (act) {
                menu.trigger_quicksave = true;
                menu.open = false;
            }
            draw_row(3, "Quick-Load Last Save", "[F9]", act, d);
            if (act) {
                menu.trigger_quickload = true;
                menu.open = false;
            }
            draw_row(4, "Settings (Video, Audio, Accessibility)", ">>", act, d);
            if (act) {
                menu.page = 1;
                menu.cursor = 0;
            }
            draw_row(5, "Controls & Key Rebinding", ">>", act, d);
            if (act) {
                menu.page = 2;
                menu.cursor = 0;
                menu.rebind_slot = -1;
            }
            brightness_row(6);
            draw_row(7, "Save Settings & Quit to Desktop", "[QUIT]", act, d);
            if (act) {
                (void)save_user_settings(settings_path, settings);
                menu.quit_requested = true;
            }
            hud.add_text(px + 24.0f, cur_y + 8.0f * sc, sc, "Seed of this world: " + menu.seed_text, 0.92f, 0.95f,
                         0.98f, 1.0f);
            cur_y += 26.0f * sc;
        }
        draw_brightness_marks(hud, px + 24.0f, cur_y + 8.0f * sc, sc, settings.brightness_steps);
    } else if (menu.page == 1) {
        bool act = false;
        int d = 0;
        char vbuf[64];

        draw_row(0, "Quality Tier", config::quality_tier_name(settings.quality_tier), act, d);
        if (act || d != 0) {
            const int cur = static_cast<int>(settings.quality_tier);
            const int nxt = (cur + (d < 0 ? 3 : 1)) % 4;
            settings.quality_tier = static_cast<config::QualityTier>(nxt);
            settings.quality_tier_explicit = true;
            settings.own.quality.reset();
            menu.renderer_dirty = true;
        }
        if (settings.render_scale_pct == 0u) {
            std::snprintf(vbuf, sizeof(vbuf), "AUTO (%u%%)",
                          settings.quality_tier == config::QualityTier::Low ? 67u : 100u);
        } else {
            std::snprintf(vbuf, sizeof(vbuf), "%u%%", static_cast<unsigned>(settings.render_scale_pct));
        }
        draw_row(1, "Resolution Scale", vbuf, act, d);
        if (act || d != 0) {
            settings.render_scale_pct = step_render_scale_pct(settings.render_scale_pct, d);
            menu.renderer_dirty = true;
        }
        const std::string gpu_lbl = format_gpu_choice_label(settings.preferred_gpu, menu.available_gpus);
        draw_row(2, "Graphics Device", gpu_lbl, act, d);
        if (act || d != 0) {
            settings.preferred_gpu = cycle_preferred_gpu(settings.preferred_gpu, menu.available_gpus, d < 0 ? -1 : 1);
            menu.gpu_restart_required = true;
            menu.status_banner = save_user_settings(settings_path, settings)
                                     ? "Saved graphics device; restart to apply."
                                     : "Failed to save settings.json";
        }
        draw_row(3, "VSync (FIFO Present)", settings.vsync ? "ON" : "OFF", act, d);
        if (act || d != 0) {
            settings.vsync = !settings.vsync;
            menu.renderer_dirty = true;
        }
        draw_row(4, "Display Mode", settings.fullscreen ? "FULLSCREEN" : "WINDOWED", act, d);
        if (act || d != 0) {
            settings.fullscreen = !settings.fullscreen;
            menu.renderer_dirty = true;
        }
        std::snprintf(vbuf, sizeof(vbuf), "%.0f deg", settings.fov_deg);
        draw_row(5, "Field of View (FOV)", vbuf, act, d);
        if (act || d != 0) {
            const float step = (d < 0) ? -5.0f : 5.0f;
            settings.fov_deg = settings.fov_deg + step;
            if (settings.fov_deg > 100.0f) settings.fov_deg = 60.0f;
            if (settings.fov_deg < 60.0f) settings.fov_deg = 100.0f;
        }
        auto vol_row = [&](int idx, const char* lbl, float& v) {
            std::snprintf(vbuf, sizeof(vbuf), "%d%%", static_cast<int>(std::llround(v * 100.0f)));
            draw_row(idx, lbl, vbuf, act, d);
            if (act || d != 0) {
                v += (d < 0) ? -0.10f : 0.10f;
                if (v > 1.01f) v = 0.0f;
                if (v < -0.01f) v = 1.0f;
                v = std::clamp(v, 0.0f, 1.0f);
            }
        };
        vol_row(6, "Master Volume", settings.master_vol);
        vol_row(7, "Music Volume", settings.music_vol);
        vol_row(8, "SFX Volume", settings.sfx_vol);
        vol_row(9, "Voice Volume", settings.voice_vol);

        std::snprintf(vbuf, sizeof(vbuf), "%.2fx", static_cast<float>(settings.bindings.mouse_sensitivity_q8) / 256.0f);
        draw_row(10, "Mouse Sensitivity", vbuf, act, d);
        if (act || d != 0) {
            int q = static_cast<int>(settings.bindings.mouse_sensitivity_q8) + ((d < 0) ? -32 : 32);
            if (q > 1024) q = 128;
            if (q < 128) q = 1024;
            settings.edit_bindings([&](auto& b) { b.mouse_sensitivity_q8 = static_cast<std::uint16_t>(q); });
            menu.bindings_dirty = true;
        }
        draw_row(11, "Invert Look Y", settings.bindings.invert_look_y ? "ON" : "OFF", act, d);
        if (act || d != 0) {
            settings.edit_bindings([invert = !settings.bindings.invert_look_y](auto& b) { b.invert_look_y = invert; });
            menu.bindings_dirty = true;
        }
        std::snprintf(vbuf, sizeof(vbuf), "%.2fx | %s | <=%.0f%%", static_cast<float>(settings.ui_scale_q8) / 256.0f,
                      settings.locale.c_str(), (static_cast<float>(settings.flicker_cap_u16) / 65535.0f) * 100.0f);
        draw_row(12, "UI Scale / Locale", vbuf, act, d);
        if (act || d != 0) {
            settings.ui_scale_q8 = (settings.ui_scale_q8 < 320u) ? 320u : ((settings.ui_scale_q8 < 384u) ? 384u : 256u);
            settings.own.ui_scale_q8.reset();
            menu.renderer_dirty = true;
        }
        const auto save_now = [&](const char* done) {
            menu.status_banner = save_user_settings(settings_path, settings) ? done : "Failed to save settings.json";
        };
        draw_row(13, "Frame Time Display (" + format_vk_label(settings.bindings.key_frame_times) + ")",
                 settings.show_frame_times ? "ON" : "OFF", act, d);
        if (act || d != 0) {
            settings.show_frame_times = !settings.show_frame_times;
            save_now(settings.show_frame_times ? "The frame time display is on." : "The frame time display is off.");
        }
        draw_row(14, "First Steps Guide", settings.first_session_guide_step < 3u ? "ON" : "OFF", act, d);
        if (act || d != 0) {
            settings.first_session_guide_step = (settings.first_session_guide_step < 3u) ? 3u : 0u;
            save_now(settings.first_session_guide_step < 3u ? "The guide starts from its first step."
                                                            : "The guide is off.");
        }
        draw_row(15, "Save Settings to Disk", "[SAVE]", act, d);
        if (act) {
            menu.status_banner = save_user_settings(settings_path, settings)
                                     ? ("Saved " + settings_path.filename().string())
                                     : "Failed to save settings.json";
        }
        draw_row(16, "Back", "<<", act, d);
        if (act) {
            menu.page = 0;
            menu.cursor = menu.main_menu ? 1 + 2 * saved_rows : 4;
        }
    } else if (menu.page == 3) {
        bool act = false;
        int d = 0;
        for (std::size_t i = 0; i < expedition_rows; ++i) {
            draw_row(static_cast<int>(i), menu.expeditions[i].label, menu.expeditions[i].age, act, d);
            if (act) {
                menu.trigger_continue = true;
                menu.continue_dir = menu.expeditions[i].dir;
                menu.open = false;
                menu.page = 0;
            }
        }
        draw_row(static_cast<int>(expedition_rows), "Back", "<<", act, d);
        if (act) {
            menu.page = 0;
            menu.cursor = 2;
        }
        if (menu.expeditions.size() > expedition_rows) {
            hud.add_text(px + 24.0f, py + ph - 50.0f * sc, sc,
                         "The " + std::to_string(expedition_rows) + " played last, of " +
                             std::to_string(menu.expeditions.size()) + ". The others stay in the saves folder.",
                         0.92f, 0.95f, 0.98f, 1.0f);
        }
    } else if (menu.page == PauseMenuState::kNewExpeditionPage) {
        bool act = false;
        int d = 0;
        type_seed(in, menu);
        draw_row(0, "Begin", "[NEW]", act, d);
        if (act) {
            menu.trigger_new_expedition = true;
            menu.open = false;
            menu.page = 0;
        }
        draw_row(1, "Seed", std::to_string(menu.new_seed), act, d);
        draw_row(2, "Another Random Seed", "", act, d);
        if (act) {
            menu.new_seed = random_seed();
            menu.new_seed_typed = false;
        }
        draw_row(3, "Back", "<<", act, d);
        if (act) {
            menu.page = 0;
            menu.cursor = saved_rows;
        }
        hud.add_text(px + 24.0f, cur_y + 8.0f * sc, sc,
                     "The seed decides what the world is like. Type digits for your own.", 0.92f, 0.95f, 0.98f, 1.0f);
    } else {
        bool act = false;
        int d = 0;
        for (std::size_t i = 0; i < kRebindSlots.size(); ++i) {
            const std::uint8_t cur_vk = settings.bindings.*(kRebindSlots[i].member);
            const std::string val =
                (menu.rebind_slot == static_cast<int>(i)) ? "<PRESS KEY...>" : ("[" + format_vk_label(cur_vk) + "]");
            draw_row(static_cast<int>(i), kRebindSlots[i].label, val, act, d);
            if (act) {
                menu.rebind_slot = static_cast<int>(i);
                menu.status_banner = std::string("Press any key for ") + kRebindSlots[i].label + " (ESC cancels)";
            }
        }
        const int base = static_cast<int>(kRebindSlots.size());
        draw_row(base + 0, "Reset Default Bindings", "[RESET]", act, d);
        if (act) {
            settings.bindings = config::InputBindings{};
            settings.own.bindings.reset();
            menu.bindings_dirty = true;
            menu.status_banner = "Restored default keyboard, mouse & gamepad bindings.";
        }
        draw_row(base + 1, "Save Bindings to Disk", "[SAVE]", act, d);
        if (act) {
            menu.status_banner = save_user_settings(settings_path, settings)
                                     ? ("Saved bindings to " + settings_path.filename().string())
                                     : "Failed to save settings.json";
        }
        draw_row(base + 2, "Back", "<<", act, d);
        if (act) {
            menu.page = 0;
            menu.cursor = menu.main_menu ? 2 + 2 * saved_rows : 5;
            menu.rebind_slot = -1;
        }
    }

    if (!menu.status_banner.empty()) {
        hud.add_text(px + 24.0f, py + ph - 26.0f * sc, sc, menu.status_banner, 0.56f, 0.96f, 0.78f, 1.0f);
    }
}

bool advance_controls_hint(ControlsHintState& state, float frame_dt_s, bool paused) noexcept {
    if (!state.active || paused) return false;
    ++state.shown_frames;
    state.shown_seconds += std::max(0.0f, frame_dt_s);
    if (state.shown_frames >= ControlsHintConfig::kMaxVisibleFrames ||
        (state.shown_frames >= ControlsHintConfig::kMinVisibleFrames &&
         state.shown_seconds >= ControlsHintConfig::kMinVisibleSeconds)) {
        state.active = false;
        return true;
    }
    return false;
}

MouseCapturePauseAction evaluate_mouse_capture_and_pause(const MouseCapturePauseInput& in) noexcept {
    MouseCapturePauseAction act{};
    if (in.pause_key_pressed) {
        if (in.pause_menu_open) {
            if (in.pause_menu_rebind_slot < 0) {
                if (in.pause_menu_page != 0) {
                    act.return_to_pause_main_page = true;
                } else {
                    act.close_pause_menu = true;
                }
            }
        } else if (in.mouse_captured) {
            act.set_capture = true;
            act.capture_value = false;
            act.released_by_escape = true;
        } else {
            act.open_pause_menu = true;
        }
        return act;
    }
    if (!in.pause_menu_open && !in.offscreen) {
        if (in.capture_toggle_key_pressed) {
            act.set_capture = true;
            act.capture_value = !in.mouse_captured;
            act.suppress_click_actions = act.capture_value;
        } else if (!in.mouse_captured && in.lmb_pressed) {
            act.set_capture = true;
            act.capture_value = true;
            act.suppress_click_actions = true;
        }
    }
    return act;
}

std::uint64_t nearest_rank_percentile_u64(std::vector<std::uint64_t> samples, double pct) {
    if (samples.empty()) return 0u;
    std::sort(samples.begin(), samples.end());
    const double rank_f = std::ceil((pct / 100.0) * static_cast<double>(samples.size()));
    const std::size_t rank = (rank_f <= 1.0) ? 1u : static_cast<std::size_t>(rank_f);
    const std::size_t idx = std::min(samples.size() - 1u, rank - 1u);
    return samples[idx];
}

FrameTimeSummary
summarize_frame_times(const std::vector<std::uint64_t>& frame_us, const std::vector<std::uint64_t>& sim_us,
                      const std::vector<std::uint64_t>& render_us, const std::vector<std::uint64_t>& gpu_shadow_us,
                      const std::vector<std::uint64_t>& gpu_main_us, const std::vector<std::uint64_t>& gpu_hud_us) {
    FrameTimeSummary out{};
    if (frame_us.empty()) return out;

    out.frames = static_cast<std::uint64_t>(frame_us.size());
    out.p50_ms = static_cast<double>(nearest_rank_percentile_u64(frame_us, 50.0)) * 0.001;
    out.p99_ms = static_cast<double>(nearest_rank_percentile_u64(frame_us, 99.0)) * 0.001;
    std::uint64_t max_us = 0u;
    std::size_t worst_idx = 0u;
    for (std::size_t i = 0; i < frame_us.size(); ++i) {
        if (frame_us[i] > 100'000u) ++out.frames_over_100ms;
        if (frame_us[i] > max_us) {
            max_us = frame_us[i];
            worst_idx = i;
        }
    }
    out.max_ms = static_cast<double>(max_us) * 0.001;
    out.worst_frame_index = static_cast<std::uint64_t>(worst_idx);
    out.sim_p50_ms = static_cast<double>(nearest_rank_percentile_u64(sim_us, 50.0)) * 0.001;
    out.render_p50_ms = static_cast<double>(nearest_rank_percentile_u64(render_us, 50.0)) * 0.001;
    out.gpu_shadow_p50_ms = static_cast<double>(nearest_rank_percentile_u64(gpu_shadow_us, 50.0)) * 0.001;
    out.gpu_main_p50_ms = static_cast<double>(nearest_rank_percentile_u64(gpu_main_us, 50.0)) * 0.001;
    out.gpu_hud_p50_ms = static_cast<double>(nearest_rank_percentile_u64(gpu_hud_us, 50.0)) * 0.001;
    const std::uint64_t worst_sim = (worst_idx < sim_us.size()) ? sim_us[worst_idx] : 0u;
    const std::uint64_t worst_ren = (worst_idx < render_us.size()) ? render_us[worst_idx] : 0u;
    out.worst_frame_pass = (worst_ren > worst_sim) ? "render_present" : "sim";

    double best_ms = out.sim_p50_ms;
    std::string best_name = "sim";
    if (!gpu_main_us.empty() || !gpu_shadow_us.empty() || !gpu_hud_us.empty()) {
        if (out.gpu_shadow_p50_ms > best_ms) {
            best_ms = out.gpu_shadow_p50_ms;
            best_name = "gpu_shadow";
        }
        if (out.gpu_main_p50_ms > best_ms) {
            best_ms = out.gpu_main_p50_ms;
            best_name = "gpu_main";
        }
        if (out.gpu_hud_p50_ms > best_ms) {
            best_ms = out.gpu_hud_p50_ms;
            best_name = "gpu_hud";
        }
        const double present_other_ms =
            std::max(0.0, out.render_p50_ms - (out.gpu_shadow_p50_ms + out.gpu_main_p50_ms + out.gpu_hud_p50_ms));
        if (present_other_ms > best_ms) {
            best_ms = present_other_ms;
            best_name = "render_present";
        }
    } else if (out.render_p50_ms > best_ms) {
        best_ms = out.render_p50_ms;
        best_name = "render_present";
    }
    (void)best_ms;
    out.slowest_pass = std::move(best_name);
    return out;
}

FrameTimeSummary summarize_frame_times(const FrameTimeSamples& samples) {
    if (samples.frame_us.empty()) {
        return FrameTimeSummary{};
    }
    const bool has_breakdown = !samples.sim_input_us.empty() || !samples.sim_movement_us.empty() ||
                               !samples.sim_creatures_us.empty() || !samples.sim_world_us.empty() ||
                               !samples.sim_audio_us.empty() || !samples.render_record_us.empty() ||
                               !samples.render_submit_us.empty() || !samples.render_wait_display_us.empty();
    if (!has_breakdown) {
        FrameTimeSummary base = summarize_frame_times(samples.frame_us, samples.sim_us, samples.render_us,
                                                      samples.gpu_shadow_us, samples.gpu_main_us, samples.gpu_hud_us);
        base.sim_steps_20hz = samples.sim_steps_20hz;
        base.chunk_border_crossings = samples.chunk_border_crossings;
        base.chunk_cross_max_ms = static_cast<double>(samples.chunk_cross_max_us) * 0.001;
        return base;
    }

    FrameTimeSummary out{};
    out.frames = static_cast<std::uint64_t>(samples.frame_us.size());
    out.sim_steps_20hz = samples.sim_steps_20hz;
    out.chunk_border_crossings = samples.chunk_border_crossings;
    out.chunk_cross_max_ms = static_cast<double>(samples.chunk_cross_max_us) * 0.001;
    out.p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.frame_us, 50.0)) * 0.001;
    out.p99_ms = static_cast<double>(nearest_rank_percentile_u64(samples.frame_us, 99.0)) * 0.001;
    std::uint64_t max_us = 0u;
    std::size_t worst_idx = 0u;
    for (std::size_t i = 0; i < samples.frame_us.size(); ++i) {
        if (samples.frame_us[i] > 100'000u) ++out.frames_over_100ms;
        if (samples.frame_us[i] > max_us) {
            max_us = samples.frame_us[i];
            worst_idx = i;
        }
    }
    out.max_ms = static_cast<double>(max_us) * 0.001;
    out.worst_frame_index = static_cast<std::uint64_t>(worst_idx);
    auto sample_at = [&](const std::vector<std::uint64_t>& v) noexcept -> std::uint64_t {
        return (worst_idx < v.size()) ? v[worst_idx] : 0u;
    };
    struct WorstEntry {
        const char* name;
        std::uint64_t us;
    };
    const WorstEntry worst_passes[] = {
        {"sim_input", sample_at(samples.sim_input_us)},
        {"sim_movement", sample_at(samples.sim_movement_us)},
        {"sim_creatures", sample_at(samples.sim_creatures_us)},
        {"sim_world", sample_at(samples.sim_world_us)},
        {"sim_audio", sample_at(samples.sim_audio_us)},
        {"render_record", sample_at(samples.render_record_us)},
        {"render_submit", sample_at(samples.render_submit_us)},
        {"render_wait_display", sample_at(samples.render_wait_display_us)},
    };
    std::uint64_t worst_pass_us = worst_passes[0].us;
    const char* worst_pass_name = worst_passes[0].name;
    for (const auto& wp : worst_passes) {
        if (wp.us > worst_pass_us) {
            worst_pass_us = wp.us;
            worst_pass_name = wp.name;
        }
    }
    out.worst_frame_pass = worst_pass_name;
    out.sim_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.sim_us, 50.0)) * 0.001;
    out.sim_input_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.sim_input_us, 50.0)) * 0.001;
    out.sim_movement_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.sim_movement_us, 50.0)) * 0.001;
    out.sim_creatures_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.sim_creatures_us, 50.0)) * 0.001;
    out.sim_world_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.sim_world_us, 50.0)) * 0.001;
    out.sim_audio_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.sim_audio_us, 50.0)) * 0.001;
    out.render_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.render_us, 50.0)) * 0.001;
    out.render_record_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.render_record_us, 50.0)) * 0.001;
    out.render_submit_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.render_submit_us, 50.0)) * 0.001;
    out.render_wait_display_p50_ms =
        static_cast<double>(nearest_rank_percentile_u64(samples.render_wait_display_us, 50.0)) * 0.001;
    out.gpu_shadow_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.gpu_shadow_us, 50.0)) * 0.001;
    out.gpu_main_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.gpu_main_us, 50.0)) * 0.001;
    out.gpu_hud_p50_ms = static_cast<double>(nearest_rank_percentile_u64(samples.gpu_hud_us, 50.0)) * 0.001;

    struct PassEntry {
        const char* name;
        double ms;
    };
    const PassEntry passes[] = {
        {"sim_input", out.sim_input_p50_ms},
        {"sim_movement", out.sim_movement_p50_ms},
        {"sim_creatures", out.sim_creatures_p50_ms},
        {"sim_world", out.sim_world_p50_ms},
        {"sim_audio", out.sim_audio_p50_ms},
        {"render_record", out.render_record_p50_ms},
        {"render_submit", out.render_submit_p50_ms},
        {"render_wait_display", out.render_wait_display_p50_ms},
        {"gpu_shadow", out.gpu_shadow_p50_ms},
        {"gpu_main", out.gpu_main_p50_ms},
        {"gpu_hud", out.gpu_hud_p50_ms},
    };
    double best_ms = passes[0].ms;
    const char* best_name = passes[0].name;
    for (const auto& p : passes) {
        if (p.ms > best_ms) {
            best_ms = p.ms;
            best_name = p.name;
        }
    }
    out.slowest_pass = best_name;
    return out;
}

std::string format_fatal_startup_dialog_message(std::string_view phase, std::string_view detail,
                                                render::VulkanInitFailureKind vk_failure,
                                                std::uint32_t detected_api_version, std::string_view log_path) {
    std::string body;
    switch (vk_failure) {
    case render::VulkanInitFailureKind::NoVulkanDriver:
        body = "No Vulkan driver was found on this system.\n\n"
               "Please install or update your graphics driver (Intel, AMD, or NVIDIA) "
               "with Vulkan 1.2+ support, then restart Procedural Dungeons.";
        break;
    case render::VulkanInitFailureKind::VulkanVersionTooOld:
        if (detected_api_version != 0u) {
            const unsigned major = (detected_api_version >> 22) & 0x7Fu;
            const unsigned minor = (detected_api_version >> 12) & 0x3FFu;
            const unsigned patch = detected_api_version & 0xFFFu;
            char ver_buf[64];
            std::snprintf(ver_buf, sizeof(ver_buf), "%u.%u.%u", major, minor, patch);
            body = "Your Vulkan driver version is too old (detected Vulkan " + std::string(ver_buf) +
                   "; Vulkan 1.2 or newer is required).\n\n"
                   "Please update your graphics driver from your GPU vendor, then restart Procedural Dungeons.";
        } else {
            body = "Your Vulkan driver version is too old (Vulkan 1.2 or newer is required).\n\n"
                   "Please update your graphics driver from your GPU vendor, then restart Procedural Dungeons.";
        }
        break;
    case render::VulkanInitFailureKind::NoSuitableDevice:
        body = "No suitable Vulkan graphics device was found.\n\n"
               "Make sure your GPU is enabled and has an up-to-date Vulkan 1.2+ driver "
               "with graphics and presentation support, then restart Procedural Dungeons.";
        break;
    case render::VulkanInitFailureKind::None:
    case render::VulkanInitFailureKind::Other:
        body = "Procedural Dungeons failed during startup (" + std::string(phase) + ").";
        break;
    }
    body += "\n\nDetails:\n";
    body += detail;
    body += "\n\nStartup log:\n";
    body += log_path;
    return body;
}

std::uint32_t lights_anew_of(config::QualityTier tier) noexcept {
    switch (tier) {
    case config::QualityTier::Low:
        return 1u;
    case config::QualityTier::Medium:
        return 2u;
    case config::QualityTier::High:
        return 4u;
    case config::QualityTier::Ultra:
        return 6u;
    }
    return 1u;
}

} // namespace islwe::game
