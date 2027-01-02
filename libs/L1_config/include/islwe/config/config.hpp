#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::config {

enum class QualityTier : std::uint8_t {
    Low = 0,
    Medium = 1,
    High = 2,
    Ultra = 3,
};

enum class DeviceClass : std::uint8_t {
    Other = 0,
    IntegratedGpu = 1,
    DiscreteGpu = 2,
    VirtualGpu = 3,
    Cpu = 4,
};

// The generators of a world: what makes its rock, its places and what stands in them. A save names them, and a world
// keeps those that made it (§7.4, §16.1.3). Whatever changes a new world asks `world::World::generator()` or
// `runtime::InfiniteWorldStreamer::generator()` and compares with >=.
enum class WorldGenerator : std::uint32_t {
    V300 = 3, // Every world made before 3.7.0; those of 2.x and the first of 3.x say 2
    V370 = 4,
};
inline constexpr WorldGenerator kNewestGenerator = WorldGenerator::V370;

struct IdentityConfig {
    std::string preset_id{"default"};
    std::uint32_t generator_epoch{static_cast<std::uint32_t>(kNewestGenerator)};
    std::uint32_t history_years{250};
    std::int32_t geothermal_bias_mK_per_m{0};
    std::uint16_t karst_solubility_scale_u16{32768};
    std::uint16_t ore_richness_u16{32768};
};

struct GameplayConfig {
    std::uint32_t fixed_step_ticks{6'000};     // 20 Hz authoritative simulation at 120 kHz (50 ms = 6,000 ticks)
    std::uint16_t hazard_lethality_u16{32768}; // Normal = 0.5
    std::uint16_t gas_emission_scale_u16{32768};
    std::uint16_t seismic_rate_u16{32768};
    bool enable_firedamp_deflagration{true};
    bool enable_silt_out{true};
    bool enable_rescue_expeditions{true};
};

// Configurable Keyboard, Mouse & Gamepad Remapping + Hold/Toggle Accessibility (§15.5)
struct InputBindings {
    std::uint8_t key_forward{'W'};
    std::uint8_t key_back{'S'};
    std::uint8_t key_left{'A'};
    std::uint8_t key_right{'D'};
    std::uint8_t key_jump{0x20}; // Space
    std::uint8_t key_crouch{'C'};
    std::uint8_t key_crawl{0x11};  // Ctrl
    std::uint8_t key_sprint{0x10}; // Shift
    std::uint8_t key_interact{'E'};
    std::uint8_t key_hammer{'H'};
    std::uint8_t key_excavate{'R'};
    std::uint8_t key_lantern{'L'};
    std::uint8_t key_flare{'G'};
    std::uint8_t key_blaze{'B'};
    std::uint8_t key_piton{'T'};
    std::uint8_t key_breadcrumb{'K'};
    std::uint8_t key_beacon{'X'};
    std::uint8_t key_voice{'V'};
    std::uint8_t key_transit{'Y'};
    std::uint8_t key_free_fly{'F'};

    // Extended keyboard bindings (AP7-B10, AP8-A9, §15.5)
    std::uint8_t key_descend{'Q'};
    std::uint8_t key_radar_zoom{0x09}; // Tab
    std::uint8_t key_slice_down{0xDB}; // '[' (portable VK_OEM_4, never VK_LWIN 0x5B)
    std::uint8_t key_slice_up{0xDD};   // ']' (portable VK_OEM_6, never VK_APPS 0x5D)
    std::uint8_t key_craft_1{'1'};
    std::uint8_t key_craft_2{'2'};
    std::uint8_t key_craft_3{'3'};
    std::uint8_t key_craft_4{'4'};
    std::uint8_t key_quicksave{0x74}; // F5
    std::uint8_t key_quickload{0x78}; // F9
    std::uint8_t key_mouse_capture{'M'};
    std::uint8_t key_parchment_map{'P'};
    std::uint8_t key_pause{0x1B};       // Esc
    std::uint8_t key_frame_times{0x76}; // F7

    // Mouse button bindings (0=None, 1=LMB, 2=RMB, 3=MMB) (§15.5, AP8-A9)
    std::uint8_t mouse_btn_hammer{1};
    std::uint8_t mouse_btn_look{2};
    std::uint8_t mouse_btn_interact{3};

    // Gamepad button-to-action VK bindings shared across Win32 XInput & Linux evdev/js0 (§15.6.1, §15.5, AP7-B11,
    // AP8-A9)
    std::uint8_t pad_btn_south{0x20}; // A / Cross -> Space (Jump)
    std::uint8_t pad_btn_east{'C'};   // B / Circle -> Crouch
    std::uint8_t pad_btn_west{'E'};   // X / Square -> Interact
    std::uint8_t pad_btn_north{'L'};  // Y / Triangle -> Lantern
    std::uint8_t pad_btn_rb{'H'};     // RB / R1 -> Survey Hammer
    std::uint8_t pad_btn_lb{'R'};     // LB / L1 -> Excavate
    std::uint8_t pad_trigger_rt{'H'}; // RT / R2 -> Survey Hammer
    std::uint8_t pad_trigger_lt{'L'}; // LT / L2 -> Lantern

    std::uint16_t mouse_sensitivity_q8{256};        // 1.0x (Q8.8)
    std::uint16_t gamepad_look_sensitivity_q8{256}; // 1.0x (Q8.8)
    std::uint16_t gamepad_deadzone_u16{7'864};      // ~12% radial deadzone
    bool invert_look_y{false};

    // Hold-vs-Toggle physical accessibility options (§15.5)
    bool toggle_crouch{false};
    bool toggle_crawl{false};
    bool toggle_sprint{false};
    bool toggle_climb{false};

    bool operator==(const InputBindings&) const = default;
};

struct PresentationConfig {
    QualityTier quality_tier{QualityTier::High};
    HardwareTier hardware_tier{HardwareTier::A1};
    std::uint16_t render_scale_q8{256}; // Internal resolution scale in Q8.8 ([128, 256])
    std::string upscaler{"none"};       // "none", "native", "fsr", "xess", "dlss"
    std::string audio_device{"default"};
    std::uint32_t shadow_cubemap_size{512};
    bool shadows_enabled{true};
    bool volumetric_dust_enabled{true};
    std::uint32_t max_point_lights{128};
    std::uint32_t max_cached_chunk_meshes{96};
    std::uint32_t max_cached_chunk_plans{320};
    std::uint32_t pbr_texture_size{128};
    std::string locale{"en"};
    std::uint16_t ui_scale_q8{256};      // 1.0x (range 256..448 -> 1.0x..1.75x)
    std::uint16_t flicker_cap_u16{5243}; // <= 8% flicker amplitude cap (§15.5)
    InputBindings bindings{};
};

struct RuleStack {
    Seed128 master_seed{};
    IdentityConfig identity{};
    GameplayConfig gameplay{};
    PresentationConfig presentation{};

    Blake3Hash identity_hash{};
    Blake3Hash gameplay_hash{};
    Blake3Hash presentation_hash{};
};

[[nodiscard]] std::vector<std::string_view> list_rule_presets();
[[nodiscard]] bool is_valid_rule_preset(std::string_view preset_id) noexcept;
[[nodiscard]] Result<RuleStack> resolve_rule_stack(std::string_view preset_id, const Seed128& seed,
                                                   WorldGenerator generator = kNewestGenerator);
[[nodiscard]] constexpr WorldGenerator generator_of(const IdentityConfig& identity) noexcept {
    return identity.generator_epoch < static_cast<std::uint32_t>(WorldGenerator::V370) ? WorldGenerator::V300
                                                                                       : WorldGenerator::V370;
}

[[nodiscard]] Blake3Hash compute_identity_hash(const RuleStack& stack);
[[nodiscard]] Blake3Hash compute_gameplay_hash(const RuleStack& stack);
[[nodiscard]] Blake3Hash compute_presentation_hash(const RuleStack& stack);
void recompute_hashes(RuleStack& stack);

// Mutates ONLY PresentationConfig & presentation_hash; identity_hash and gameplay_hash stay bit-identical (§3.6.2)
void apply_quality_tier(RuleStack& stack, QualityTier tier);
void apply_hardware_tier(RuleStack& stack, HardwareTier tier);
[[nodiscard]] const char* quality_tier_name(QualityTier tier) noexcept;
[[nodiscard]] const char* quality_tier_lower_name(QualityTier tier) noexcept;
[[nodiscard]] const char* device_class_name(DeviceClass device_class) noexcept;
[[nodiscard]] QualityTier select_quality_tier_for_device(QualityTier configured_tier, DeviceClass device_class,
                                                         bool is_software_rasterizer,
                                                         bool has_explicit_override) noexcept;
[[nodiscard]] Result<QualityTier> parse_quality_tier(std::string_view name);
[[nodiscard]] Result<HardwareTier> parse_hardware_tier(std::string_view name);
[[nodiscard]] bool is_supported_locale(std::string_view locale) noexcept;
[[nodiscard]] bool is_supported_upscaler(std::string_view upscaler) noexcept;
[[nodiscard]] JsonValue input_bindings_to_json(const InputBindings& b);
[[nodiscard]] Result<InputBindings> parse_input_bindings_json(std::string_view json_text);
[[nodiscard]] Result<void> apply_rule_overrides_toml(RuleStack& stack, std::string_view toml_text);
[[nodiscard]] JsonValue rule_stack_to_json(const RuleStack& stack);

} // namespace islwe::config
