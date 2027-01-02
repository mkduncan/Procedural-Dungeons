#include "islwe/config/config.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace islwe::config {

namespace {

struct PresetDef {
    std::string_view id;
    IdentityConfig identity;
    GameplayConfig gameplay;
};

const std::array<PresetDef, 5>& presets_table() {
    constexpr auto kNewest = static_cast<std::uint32_t>(kNewestGenerator);
    static const std::array<PresetDef, 5> kTable = {
        {{"default", IdentityConfig{"default", kNewest, 250, 0, 32768, 32768},
          GameplayConfig{6'000, 32768, 32768, 32768, true, true, true}},
         {"hardcore_karst", IdentityConfig{"hardcore_karst", kNewest, 350, 4, 49152, 28672},
          GameplayConfig{6'000, 49152, 45056, 45056, true, true, true}},
         {"abyssal_expedition", IdentityConfig{"abyssal_expedition", kNewest, 450, 12, 36864, 49152},
          GameplayConfig{6'000, 40960, 40960, 49152, true, true, true}},
         {"peaceful_survey", IdentityConfig{"peaceful_survey", kNewest, 180, -4, 32768, 36864},
          GameplayConfig{6'000, 12288, 16384, 16384, false, true, true}},
         {"determinism_reference", IdentityConfig{"determinism_reference", kNewest, 200, 0, 32768, 32768},
          GameplayConfig{6'000, 32768, 32768, 32768, true, true, true}}}};
    return kTable;
}

} // namespace

std::vector<std::string_view> list_rule_presets() {
    const auto& presets = presets_table();
    std::vector<std::string_view> out;
    out.reserve(presets.size());
    for (const auto& p : presets)
        out.push_back(p.id);
    return out;
}

bool is_valid_rule_preset(std::string_view preset_id) noexcept {
    constexpr std::array<std::string_view, 5> kPresetIds = {"default", "hardcore_karst", "abyssal_expedition",
                                                            "peaceful_survey", "determinism_reference"};
    for (const auto id : kPresetIds) {
        if (id == preset_id) return true;
    }
    return false;
}

Result<RuleStack> resolve_rule_stack(std::string_view preset_id, const Seed128& seed, WorldGenerator generator) {
    for (const auto& p : presets_table()) {
        if (p.id == preset_id) {
            RuleStack s{};
            s.master_seed = seed;
            s.identity = p.identity;
            s.identity.generator_epoch = static_cast<std::uint32_t>(generator);
            s.gameplay = p.gameplay;
            apply_quality_tier(s, QualityTier::High);
            recompute_hashes(s);
            return s;
        }
    }
    return std::unexpected(
        Error{FailureKind::InputValidation, "resolve_rule_stack", "Unknown rule preset: " + std::string(preset_id)});
}

Blake3Hash compute_identity_hash(const RuleStack& stack) {
    JsonValue j = JsonValue::object();
    j["seed"] = hex_encode(stack.master_seed);
    j["preset_id"] = stack.identity.preset_id;
    j["generator_epoch"] = static_cast<std::int64_t>(stack.identity.generator_epoch);
    j["history_years"] = static_cast<std::int64_t>(stack.identity.history_years);
    j["geothermal_bias_mK_per_m"] = static_cast<std::int64_t>(stack.identity.geothermal_bias_mK_per_m);
    j["karst_solubility_scale_u16"] = static_cast<std::int64_t>(stack.identity.karst_solubility_scale_u16);
    j["ore_richness_u16"] = static_cast<std::int64_t>(stack.identity.ore_richness_u16);
    return blake3_hash(j.to_canonical_json());
}

Blake3Hash compute_gameplay_hash(const RuleStack& stack) {
    const Blake3Hash id_hash = compute_identity_hash(stack);
    JsonValue j = JsonValue::object();
    j["identity_hash"] = hex_encode(id_hash);
    j["fixed_step_ticks"] = static_cast<std::int64_t>(stack.gameplay.fixed_step_ticks);
    j["hazard_lethality_u16"] = static_cast<std::int64_t>(stack.gameplay.hazard_lethality_u16);
    j["gas_emission_scale_u16"] = static_cast<std::int64_t>(stack.gameplay.gas_emission_scale_u16);
    j["seismic_rate_u16"] = static_cast<std::int64_t>(stack.gameplay.seismic_rate_u16);
    j["enable_firedamp_deflagration"] = stack.gameplay.enable_firedamp_deflagration;
    j["enable_silt_out"] = stack.gameplay.enable_silt_out;
    j["enable_rescue_expeditions"] = stack.gameplay.enable_rescue_expeditions;
    return blake3_hash(j.to_canonical_json());
}

Blake3Hash compute_presentation_hash(const RuleStack& stack) {
    JsonValue j = JsonValue::object();
    j["quality_tier"] = quality_tier_name(stack.presentation.quality_tier);
    j["hardware_tier"] = hardware_tier_name(stack.presentation.hardware_tier);
    j["render_scale_q8"] = static_cast<std::int64_t>(stack.presentation.render_scale_q8);
    j["upscaler"] = stack.presentation.upscaler;
    j["audio_device"] = stack.presentation.audio_device;
    j["shadow_cubemap_size"] = static_cast<std::int64_t>(stack.presentation.shadow_cubemap_size);
    j["shadows_enabled"] = stack.presentation.shadows_enabled;
    j["volumetric_dust_enabled"] = stack.presentation.volumetric_dust_enabled;
    j["max_point_lights"] = static_cast<std::int64_t>(stack.presentation.max_point_lights);
    j["max_cached_chunk_meshes"] = static_cast<std::int64_t>(stack.presentation.max_cached_chunk_meshes);
    j["max_cached_chunk_plans"] = static_cast<std::int64_t>(stack.presentation.max_cached_chunk_plans);
    j["pbr_texture_size"] = static_cast<std::int64_t>(stack.presentation.pbr_texture_size);
    j["locale"] = stack.presentation.locale;
    j["ui_scale_q8"] = static_cast<std::int64_t>(stack.presentation.ui_scale_q8);
    j["flicker_cap_u16"] = static_cast<std::int64_t>(stack.presentation.flicker_cap_u16);
    j["bindings"] = input_bindings_to_json(stack.presentation.bindings);
    return blake3_hash(j.to_canonical_json());
}

void recompute_hashes(RuleStack& stack) {
    stack.identity_hash = compute_identity_hash(stack);
    stack.gameplay_hash = compute_gameplay_hash(stack);
    stack.presentation_hash = compute_presentation_hash(stack);
}

void apply_quality_tier(RuleStack& stack, QualityTier tier) {
    stack.presentation.quality_tier = tier;
    switch (tier) {
    case QualityTier::Low:
        stack.presentation.hardware_tier = HardwareTier::A0;
        stack.presentation.render_scale_q8 = 172u;
        stack.presentation.shadow_cubemap_size = 256;
        stack.presentation.shadows_enabled = true;
        stack.presentation.volumetric_dust_enabled = false;
        stack.presentation.max_point_lights = 128;
        stack.presentation.max_cached_chunk_meshes = 48;
        stack.presentation.max_cached_chunk_plans = 256;
        stack.presentation.pbr_texture_size = 64;
        break;
    case QualityTier::Medium:
        stack.presentation.hardware_tier = HardwareTier::A1;
        stack.presentation.render_scale_q8 = 256u;
        stack.presentation.shadow_cubemap_size = 256;
        stack.presentation.shadows_enabled = true;
        stack.presentation.volumetric_dust_enabled = true;
        stack.presentation.max_point_lights = 128;
        stack.presentation.max_cached_chunk_meshes = 64;
        stack.presentation.max_cached_chunk_plans = 320;
        stack.presentation.pbr_texture_size = 64;
        break;
    case QualityTier::High:
        stack.presentation.hardware_tier = HardwareTier::A1;
        stack.presentation.render_scale_q8 = 256u;
        stack.presentation.shadow_cubemap_size = 512;
        stack.presentation.shadows_enabled = true;
        stack.presentation.volumetric_dust_enabled = true;
        stack.presentation.max_point_lights = 128;
        stack.presentation.max_cached_chunk_meshes = 96;
        stack.presentation.max_cached_chunk_plans = 320;
        stack.presentation.pbr_texture_size = 128;
        break;
    case QualityTier::Ultra:
        stack.presentation.hardware_tier = HardwareTier::A2;
        stack.presentation.render_scale_q8 = 256u;
        stack.presentation.shadow_cubemap_size = 1024;
        stack.presentation.shadows_enabled = true;
        stack.presentation.volumetric_dust_enabled = true;
        stack.presentation.max_point_lights = 128;
        stack.presentation.max_cached_chunk_meshes = 160;
        stack.presentation.max_cached_chunk_plans = 512;
        stack.presentation.pbr_texture_size = 128;
        break;
    }
    // Mutate ONLY presentation_hash; identity_hash and gameplay_hash are untouched
    stack.presentation_hash = compute_presentation_hash(stack);
}

void apply_hardware_tier(RuleStack& stack, HardwareTier tier) {
    const auto budget = hardware_tier_budget(tier);
    switch (tier) {
    case HardwareTier::A0:
        apply_quality_tier(stack, QualityTier::Low);
        break;
    case HardwareTier::A1:
        apply_quality_tier(stack, QualityTier::High);
        break;
    case HardwareTier::A2:
    case HardwareTier::A3:
    case HardwareTier::A4:
        apply_quality_tier(stack, QualityTier::Ultra);
        break;
    }
    stack.presentation.hardware_tier = tier;
    stack.presentation.max_cached_chunk_meshes = budget.max_cached_chunk_meshes;
    stack.presentation.max_cached_chunk_plans = budget.max_cached_chunk_plans;
    stack.presentation.render_scale_q8 = budget.max_scale_q8;
    if (tier == HardwareTier::A3) {
        stack.presentation.render_scale_q8 = budget.min_scale_q8; // 0.50x internal for 4K A3 envelope (§1.3)
    }
    stack.presentation_hash = compute_presentation_hash(stack);
}

const char* quality_tier_name(QualityTier tier) noexcept {
    switch (tier) {
    case QualityTier::Low:
        return "Low";
    case QualityTier::Medium:
        return "Medium";
    case QualityTier::High:
        return "High";
    case QualityTier::Ultra:
        return "Ultra";
    }
    return "High";
}

const char* quality_tier_lower_name(QualityTier tier) noexcept {
    switch (tier) {
    case QualityTier::Low:
        return "low";
    case QualityTier::Medium:
        return "medium";
    case QualityTier::High:
        return "high";
    case QualityTier::Ultra:
        return "ultra";
    }
    return "high";
}

const char* device_class_name(DeviceClass device_class) noexcept {
    switch (device_class) {
    case DeviceClass::IntegratedGpu:
        return "integrated";
    case DeviceClass::DiscreteGpu:
        return "discrete";
    case DeviceClass::VirtualGpu:
        return "virtual";
    case DeviceClass::Cpu:
        return "cpu";
    case DeviceClass::Other:
        break;
    }
    return "other";
}

QualityTier select_quality_tier_for_device(QualityTier configured_tier, DeviceClass device_class,
                                           bool is_software_rasterizer, bool has_explicit_override) noexcept {
    if (has_explicit_override) {
        return configured_tier;
    }
    if (is_software_rasterizer || device_class == DeviceClass::IntegratedGpu || device_class == DeviceClass::Cpu) {
        return QualityTier::Low;
    }
    return configured_tier;
}

Result<QualityTier> parse_quality_tier(std::string_view name) {
    std::string lower(name);
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (lower == "low" || lower == "0") return QualityTier::Low;
    if (lower == "medium" || lower == "med" || lower == "1") return QualityTier::Medium;
    if (lower == "high" || lower == "2") return QualityTier::High;
    if (lower == "ultra" || lower == "3") return QualityTier::Ultra;
    return std::unexpected(Error{FailureKind::InputValidation, "parse_quality_tier",
                                 "Invalid quality tier (expected low|medium|high|ultra): '" + std::string(name) + "'"});
}

Result<HardwareTier> parse_hardware_tier(std::string_view name) {
    std::string lower(name);
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (lower == "a0") return HardwareTier::A0;
    if (lower == "a1") return HardwareTier::A1;
    if (lower == "a2") return HardwareTier::A2;
    if (lower == "a3") return HardwareTier::A3;
    if (lower == "a4") return HardwareTier::A4;
    return std::unexpected(Error{FailureKind::InputValidation, "parse_hardware_tier",
                                 "Invalid hardware tier (expected A0..A4): '" + std::string(name) + "'"});
}

bool is_supported_locale(std::string_view locale) noexcept {
    return locale == "en" || locale == "ar" || locale == "en-XA";
}

bool is_supported_upscaler(std::string_view upscaler) noexcept {
    return upscaler == "none" || upscaler == "native" || upscaler == "fsr" || upscaler == "xess" || upscaler == "dlss";
}

JsonValue input_bindings_to_json(const InputBindings& b) {
    JsonValue j = JsonValue::object();
    j["key_forward"] = static_cast<std::int64_t>(b.key_forward);
    j["key_back"] = static_cast<std::int64_t>(b.key_back);
    j["key_left"] = static_cast<std::int64_t>(b.key_left);
    j["key_right"] = static_cast<std::int64_t>(b.key_right);
    j["key_jump"] = static_cast<std::int64_t>(b.key_jump);
    j["key_crouch"] = static_cast<std::int64_t>(b.key_crouch);
    j["key_crawl"] = static_cast<std::int64_t>(b.key_crawl);
    j["key_sprint"] = static_cast<std::int64_t>(b.key_sprint);
    j["key_interact"] = static_cast<std::int64_t>(b.key_interact);
    j["key_hammer"] = static_cast<std::int64_t>(b.key_hammer);
    j["key_excavate"] = static_cast<std::int64_t>(b.key_excavate);
    j["key_lantern"] = static_cast<std::int64_t>(b.key_lantern);
    j["key_flare"] = static_cast<std::int64_t>(b.key_flare);
    j["key_blaze"] = static_cast<std::int64_t>(b.key_blaze);
    j["key_piton"] = static_cast<std::int64_t>(b.key_piton);
    j["key_breadcrumb"] = static_cast<std::int64_t>(b.key_breadcrumb);
    j["key_beacon"] = static_cast<std::int64_t>(b.key_beacon);
    j["key_voice"] = static_cast<std::int64_t>(b.key_voice);
    j["key_transit"] = static_cast<std::int64_t>(b.key_transit);
    j["key_free_fly"] = static_cast<std::int64_t>(b.key_free_fly);
    j["key_descend"] = static_cast<std::int64_t>(b.key_descend);
    j["key_radar_zoom"] = static_cast<std::int64_t>(b.key_radar_zoom);
    j["key_slice_down"] = static_cast<std::int64_t>(b.key_slice_down);
    j["key_slice_up"] = static_cast<std::int64_t>(b.key_slice_up);
    j["key_craft_1"] = static_cast<std::int64_t>(b.key_craft_1);
    j["key_craft_2"] = static_cast<std::int64_t>(b.key_craft_2);
    j["key_craft_3"] = static_cast<std::int64_t>(b.key_craft_3);
    j["key_craft_4"] = static_cast<std::int64_t>(b.key_craft_4);
    j["key_quicksave"] = static_cast<std::int64_t>(b.key_quicksave);
    j["key_quickload"] = static_cast<std::int64_t>(b.key_quickload);
    j["key_mouse_capture"] = static_cast<std::int64_t>(b.key_mouse_capture);
    j["key_parchment_map"] = static_cast<std::int64_t>(b.key_parchment_map);
    j["key_pause"] = static_cast<std::int64_t>(b.key_pause);
    j["key_frame_times"] = static_cast<std::int64_t>(b.key_frame_times);
    j["mouse_btn_hammer"] = static_cast<std::int64_t>(b.mouse_btn_hammer);
    j["mouse_btn_look"] = static_cast<std::int64_t>(b.mouse_btn_look);
    j["mouse_btn_interact"] = static_cast<std::int64_t>(b.mouse_btn_interact);
    j["pad_btn_south"] = static_cast<std::int64_t>(b.pad_btn_south);
    j["pad_btn_east"] = static_cast<std::int64_t>(b.pad_btn_east);
    j["pad_btn_west"] = static_cast<std::int64_t>(b.pad_btn_west);
    j["pad_btn_north"] = static_cast<std::int64_t>(b.pad_btn_north);
    j["pad_btn_rb"] = static_cast<std::int64_t>(b.pad_btn_rb);
    j["pad_btn_lb"] = static_cast<std::int64_t>(b.pad_btn_lb);
    j["pad_trigger_rt"] = static_cast<std::int64_t>(b.pad_trigger_rt);
    j["pad_trigger_lt"] = static_cast<std::int64_t>(b.pad_trigger_lt);
    j["mouse_sensitivity_q8"] = static_cast<std::int64_t>(b.mouse_sensitivity_q8);
    j["gamepad_look_sensitivity_q8"] = static_cast<std::int64_t>(b.gamepad_look_sensitivity_q8);
    j["gamepad_deadzone_u16"] = static_cast<std::int64_t>(b.gamepad_deadzone_u16);
    j["invert_look_y"] = b.invert_look_y;
    j["toggle_crouch"] = b.toggle_crouch;
    j["toggle_crawl"] = b.toggle_crawl;
    j["toggle_sprint"] = b.toggle_sprint;
    j["toggle_climb"] = b.toggle_climb;
    return j;
}

Result<InputBindings> parse_input_bindings_json(std::string_view json_text) {
    auto parsed = parse_json(json_text);
    if (!parsed) return std::unexpected(parsed.error());
    if (!parsed->is_object()) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "parse_input_bindings_json",
                                     "InputBindings JSON root must be an object"});
    }
    const auto& obj = parsed->as_object();
    InputBindings b{};
    auto read_key = [&](const char* field, std::uint8_t& dst) -> bool {
        auto it = obj.find(field);
        if (it == obj.end()) return true;
        if (it->second.is_int()) {
            const std::int64_t v = it->second.as_int();
            if (v < 1 || v > 255) return false;
            dst = static_cast<std::uint8_t>(v);
            return true;
        }
        if (it->second.is_string()) {
            const std::string& s = it->second.as_string();
            if (s.size() == 1u) {
                if (s[0] == '[') {
                    dst = 0xDB;
                    return true;
                }
                if (s[0] == ']') {
                    dst = 0xDD;
                    return true;
                }
                dst = static_cast<std::uint8_t>(std::toupper(static_cast<unsigned char>(s[0])));
                return true;
            }
            if (s == "SPACE") {
                dst = 0x20;
                return true;
            }
            if (s == "SHIFT") {
                dst = 0x10;
                return true;
            }
            if (s == "CTRL") {
                dst = 0x11;
                return true;
            }
            if (s == "ALT") {
                dst = 0x12;
                return true;
            }
            if (s == "TAB") {
                dst = 0x09;
                return true;
            }
            if (s == "ESC" || s == "ESCAPE") {
                dst = 0x1B;
                return true;
            }
            if (s == "ENTER") {
                dst = 0x0D;
                return true;
            }
            if (s == "BACKSPACE") {
                dst = 0x08;
                return true;
            }
            if (s.size() >= 2u && (s[0] == 'F' || s[0] == 'f')) {
                int fn = 0;
                bool digits = true;
                for (std::size_t k = 1; k < s.size(); ++k) {
                    if (s[k] < '0' || s[k] > '9') {
                        digits = false;
                        break;
                    }
                    fn = fn * 10 + (s[k] - '0');
                }
                if (digits && fn >= 1 && fn <= 12) {
                    dst = static_cast<std::uint8_t>(0x6F + fn);
                    return true;
                }
            }
        }
        return false;
    };

    auto read_mouse_btn = [&](const char* field, std::uint8_t& dst) -> bool {
        auto it = obj.find(field);
        if (it == obj.end()) return true;
        if (it->second.is_int()) {
            const std::int64_t v = it->second.as_int();
            if (v < 0 || v > 3) return false;
            dst = static_cast<std::uint8_t>(v);
            return true;
        }
        if (it->second.is_string()) {
            const std::string& s = it->second.as_string();
            if (s == "NONE") {
                dst = 0;
                return true;
            }
            if (s == "LMB" || s == "LEFT") {
                dst = 1;
                return true;
            }
            if (s == "RMB" || s == "RIGHT") {
                dst = 2;
                return true;
            }
            if (s == "MMB" || s == "MIDDLE") {
                dst = 3;
                return true;
            }
        }
        return false;
    };

    if (!read_key("key_forward", b.key_forward) || !read_key("key_back", b.key_back) ||
        !read_key("key_left", b.key_left) || !read_key("key_right", b.key_right) || !read_key("key_jump", b.key_jump) ||
        !read_key("key_crouch", b.key_crouch) || !read_key("key_crawl", b.key_crawl) ||
        !read_key("key_sprint", b.key_sprint) || !read_key("key_interact", b.key_interact) ||
        !read_key("key_hammer", b.key_hammer) || !read_key("key_excavate", b.key_excavate) ||
        !read_key("key_lantern", b.key_lantern) || !read_key("key_flare", b.key_flare) ||
        !read_key("key_blaze", b.key_blaze) || !read_key("key_piton", b.key_piton) ||
        !read_key("key_breadcrumb", b.key_breadcrumb) || !read_key("key_beacon", b.key_beacon) ||
        !read_key("key_voice", b.key_voice) || !read_key("key_transit", b.key_transit) ||
        !read_key("key_free_fly", b.key_free_fly) || !read_key("key_descend", b.key_descend) ||
        !read_key("key_radar_zoom", b.key_radar_zoom) || !read_key("key_slice_down", b.key_slice_down) ||
        !read_key("key_slice_up", b.key_slice_up) || !read_key("key_craft_1", b.key_craft_1) ||
        !read_key("key_craft_2", b.key_craft_2) || !read_key("key_craft_3", b.key_craft_3) ||
        !read_key("key_craft_4", b.key_craft_4) || !read_key("key_quicksave", b.key_quicksave) ||
        !read_key("key_quickload", b.key_quickload) || !read_key("key_mouse_capture", b.key_mouse_capture) ||
        !read_key("key_parchment_map", b.key_parchment_map) || !read_key("key_pause", b.key_pause) ||
        !read_key("key_frame_times", b.key_frame_times) || !read_mouse_btn("mouse_btn_hammer", b.mouse_btn_hammer) ||
        !read_mouse_btn("mouse_btn_look", b.mouse_btn_look) ||
        !read_mouse_btn("mouse_btn_interact", b.mouse_btn_interact) || !read_key("pad_btn_south", b.pad_btn_south) ||
        !read_key("pad_btn_east", b.pad_btn_east) || !read_key("pad_btn_west", b.pad_btn_west) ||
        !read_key("pad_btn_north", b.pad_btn_north) || !read_key("pad_btn_rb", b.pad_btn_rb) ||
        !read_key("pad_btn_lb", b.pad_btn_lb) || !read_key("pad_trigger_rt", b.pad_trigger_rt) ||
        !read_key("pad_trigger_lt", b.pad_trigger_lt)) {
        return std::unexpected(Error{FailureKind::InputValidation, "parse_input_bindings_json",
                                     "Invalid virtual key or button binding in InputBindings JSON"});
    }

    if (obj.count("mouse_sensitivity_q8") && obj.at("mouse_sensitivity_q8").is_int()) {
        b.mouse_sensitivity_q8 =
            static_cast<std::uint16_t>(std::clamp<std::int64_t>(obj.at("mouse_sensitivity_q8").as_int(), 32, 1024));
    }
    if (obj.count("gamepad_look_sensitivity_q8") && obj.at("gamepad_look_sensitivity_q8").is_int()) {
        b.gamepad_look_sensitivity_q8 = static_cast<std::uint16_t>(
            std::clamp<std::int64_t>(obj.at("gamepad_look_sensitivity_q8").as_int(), 32, 1024));
    }
    if (obj.count("gamepad_deadzone_u16") && obj.at("gamepad_deadzone_u16").is_int()) {
        b.gamepad_deadzone_u16 =
            static_cast<std::uint16_t>(std::clamp<std::int64_t>(obj.at("gamepad_deadzone_u16").as_int(), 0, 32768));
    }
    if (obj.count("invert_look_y") && obj.at("invert_look_y").is_bool()) {
        b.invert_look_y = obj.at("invert_look_y").as_bool();
    }
    if (obj.count("toggle_crouch") && obj.at("toggle_crouch").is_bool()) {
        b.toggle_crouch = obj.at("toggle_crouch").as_bool();
    }
    if (obj.count("toggle_crawl") && obj.at("toggle_crawl").is_bool()) {
        b.toggle_crawl = obj.at("toggle_crawl").as_bool();
    }
    if (obj.count("toggle_sprint") && obj.at("toggle_sprint").is_bool()) {
        b.toggle_sprint = obj.at("toggle_sprint").as_bool();
    }
    if (obj.count("toggle_climb") && obj.at("toggle_climb").is_bool()) {
        b.toggle_climb = obj.at("toggle_climb").as_bool();
    }
    return Result<InputBindings>(std::in_place, b);
}

Result<void> apply_rule_overrides_toml(RuleStack& stack, std::string_view toml_text) {
    if (toml_text.size() >= 3u && static_cast<unsigned char>(toml_text[0]) == 0xEFu &&
        static_cast<unsigned char>(toml_text[1]) == 0xBBu && static_cast<unsigned char>(toml_text[2]) == 0xBFu) {
        toml_text.remove_prefix(3u);
    }
    auto parsed = parse_toml(toml_text);
    if (!parsed) return std::unexpected(parsed.error());
    const auto& tbl = *parsed;

    RuleStack updated = stack;
    for (const auto& [k, val] : tbl) {
        auto require_int = [&](std::int64_t lo, std::int64_t hi) -> Result<std::int64_t> {
            if (!val.is_int()) {
                return std::unexpected(
                    Error{FailureKind::InputValidation, "apply_rule_overrides_toml", "Expected integer for key: " + k});
            }
            const std::int64_t iv = val.as_int();
            if (iv < lo || iv > hi) {
                return std::unexpected(Error{FailureKind::InputValidation, "apply_rule_overrides_toml",
                                             "Out-of-range integer for key: " + k});
            }
            return iv;
        };
        auto require_bool = [&]() -> Result<bool> {
            if (!val.is_bool()) {
                return std::unexpected(
                    Error{FailureKind::InputValidation, "apply_rule_overrides_toml", "Expected boolean for key: " + k});
            }
            return val.as_bool();
        };
        auto require_str = [&]() -> Result<std::string> {
            if (!val.is_string()) {
                return std::unexpected(
                    Error{FailureKind::InputValidation, "apply_rule_overrides_toml", "Expected string for key: " + k});
            }
            return val.as_string();
        };

        if (k == "identity.history_years") {
            auto r = require_int(100, 500);
            if (!r) return std::unexpected(r.error());
            updated.identity.history_years = static_cast<std::uint32_t>(*r);
        } else if (k == "identity.geothermal_bias_mK_per_m") {
            auto r = require_int(-20, 40);
            if (!r) return std::unexpected(r.error());
            updated.identity.geothermal_bias_mK_per_m = static_cast<std::int32_t>(*r);
        } else if (k == "identity.karst_solubility_scale_u16") {
            auto r = require_int(0, 65535);
            if (!r) return std::unexpected(r.error());
            updated.identity.karst_solubility_scale_u16 = static_cast<std::uint16_t>(*r);
        } else if (k == "identity.ore_richness_u16") {
            auto r = require_int(0, 65535);
            if (!r) return std::unexpected(r.error());
            updated.identity.ore_richness_u16 = static_cast<std::uint16_t>(*r);
        } else if (k == "gameplay.fixed_step_ticks") {
            auto r = require_int(120, 120'000);
            if (!r) return std::unexpected(r.error());
            updated.gameplay.fixed_step_ticks = static_cast<std::uint32_t>(*r);
        } else if (k == "gameplay.fixed_step_ms") {
            auto r = require_int(10, 1000);
            if (!r) return std::unexpected(r.error());
            updated.gameplay.fixed_step_ticks = static_cast<std::uint32_t>(*r * 120LL);
        } else if (k == "gameplay.hazard_lethality_u16") {
            auto r = require_int(0, 65535);
            if (!r) return std::unexpected(r.error());
            updated.gameplay.hazard_lethality_u16 = static_cast<std::uint16_t>(*r);
        } else if (k == "gameplay.gas_emission_scale_u16") {
            auto r = require_int(0, 65535);
            if (!r) return std::unexpected(r.error());
            updated.gameplay.gas_emission_scale_u16 = static_cast<std::uint16_t>(*r);
        } else if (k == "gameplay.seismic_rate_u16") {
            auto r = require_int(0, 65535);
            if (!r) return std::unexpected(r.error());
            updated.gameplay.seismic_rate_u16 = static_cast<std::uint16_t>(*r);
        } else if (k == "gameplay.enable_firedamp_deflagration") {
            auto r = require_bool();
            if (!r) return std::unexpected(r.error());
            updated.gameplay.enable_firedamp_deflagration = *r;
        } else if (k == "gameplay.enable_silt_out") {
            auto r = require_bool();
            if (!r) return std::unexpected(r.error());
            updated.gameplay.enable_silt_out = *r;
        } else if (k == "gameplay.enable_rescue_expeditions") {
            auto r = require_bool();
            if (!r) return std::unexpected(r.error());
            updated.gameplay.enable_rescue_expeditions = *r;
        } else if (k == "presentation.quality_tier") {
            auto r = require_str();
            if (!r) return std::unexpected(r.error());
            auto qr = parse_quality_tier(*r);
            if (!qr) return std::unexpected(qr.error());
            apply_quality_tier(updated, *qr);
        } else if (k == "presentation.hardware_tier") {
            auto r = require_str();
            if (!r) return std::unexpected(r.error());
            auto hr = parse_hardware_tier(*r);
            if (!hr) return std::unexpected(hr.error());
            apply_hardware_tier(updated, *hr);
        } else if (k == "presentation.render_scale_q8") {
            auto r = require_int(128, 256);
            if (!r) return std::unexpected(r.error());
            updated.presentation.render_scale_q8 = static_cast<std::uint16_t>(*r);
        } else if (k == "presentation.upscaler") {
            auto r = require_str();
            if (!r) return std::unexpected(r.error());
            if (!is_supported_upscaler(*r)) {
                return std::unexpected(
                    Error{FailureKind::InputValidation, "apply_rule_overrides_toml", "Unsupported upscaler: " + *r});
            }
            updated.presentation.upscaler = *r;
        } else if (k == "presentation.audio_device") {
            auto r = require_str();
            if (!r) return std::unexpected(r.error());
            if (r->empty()) {
                return std::unexpected(
                    Error{FailureKind::InputValidation, "apply_rule_overrides_toml", "Empty audio_device"});
            }
            updated.presentation.audio_device = *r;
        } else if (k == "presentation.locale") {
            auto r = require_str();
            if (!r) return std::unexpected(r.error());
            if (!is_supported_locale(*r)) {
                return std::unexpected(
                    Error{FailureKind::InputValidation, "apply_rule_overrides_toml", "Unsupported locale: " + *r});
            }
            updated.presentation.locale = *r;
        } else if (k == "presentation.ui_scale_q8") {
            auto r = require_int(256, 448);
            if (!r) return std::unexpected(r.error());
            updated.presentation.ui_scale_q8 = static_cast<std::uint16_t>(*r);
        } else if (k == "presentation.flicker_cap_u16") {
            auto r = require_int(0, 5243);
            if (!r) return std::unexpected(r.error());
            updated.presentation.flicker_cap_u16 = static_cast<std::uint16_t>(*r);
        } else {
            return std::unexpected(
                Error{FailureKind::InputValidation, "apply_rule_overrides_toml", "Unknown override key: " + k});
        }
    }
    recompute_hashes(updated);
    stack = std::move(updated);
    return {};
}

JsonValue rule_stack_to_json(const RuleStack& stack) {
    JsonValue j = JsonValue::object();
    j["preset_id"] = stack.identity.preset_id;
    j["quality_tier"] = quality_tier_name(stack.presentation.quality_tier);
    j["hardware_tier"] = hardware_tier_name(stack.presentation.hardware_tier);
    j["render_scale_q8"] = static_cast<std::int64_t>(stack.presentation.render_scale_q8);
    j["upscaler"] = stack.presentation.upscaler;
    j["audio_device"] = stack.presentation.audio_device;
    j["identity_hash"] = hex_encode(stack.identity_hash);
    j["gameplay_hash"] = hex_encode(stack.gameplay_hash);
    j["presentation_hash"] = hex_encode(stack.presentation_hash);
    return j;
}

} // namespace islwe::config
