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

struct IdentityConfig {
    std::string preset_id{"default"};
    std::uint32_t generator_epoch{2};
    std::uint32_t history_years{250};
    std::int32_t geothermal_bias_mK_per_m{0};
    std::uint16_t karst_solubility_scale_u16{32768};
    std::uint16_t ore_richness_u16{32768};
};

struct GameplayConfig {
    std::uint32_t fixed_step_ms{50};           // 20 Hz authoritative simulation
    std::uint16_t hazard_lethality_u16{32768}; // Normal = 0.5
    std::uint16_t gas_emission_scale_u16{32768};
    std::uint16_t seismic_rate_u16{32768};
    bool enable_firedamp_deflagration{true};
    bool enable_silt_out{true};
    bool enable_rescue_expeditions{true};
};

// Configurable Keyboard, Mouse & Gamepad Remapping + Hold/Toggle Accessibility (§19.3)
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

    std::uint16_t mouse_sensitivity_q8{256};        // 1.0x (Q8.8)
    std::uint16_t gamepad_look_sensitivity_q8{256}; // 1.0x (Q8.8)
    std::uint16_t gamepad_deadzone_u16{7'864};      // ~12% radial deadzone
    bool invert_look_y{false};

    // Hold-vs-Toggle physical accessibility options (§19.3)
    bool toggle_crouch{false};
    bool toggle_crawl{false};
    bool toggle_sprint{false};
    bool toggle_climb{false};
};

struct PresentationConfig {
    QualityTier quality_tier{QualityTier::High};
    std::uint32_t shadow_cubemap_size{512};
    bool shadows_enabled{true};
    bool volumetric_dust_enabled{true};
    std::uint32_t max_point_lights{16};
    std::uint32_t max_cached_chunk_meshes{96};
    std::uint32_t pbr_texture_size{128};
    std::string locale{"en"};
    std::uint16_t ui_scale_q8{256};      // 1.0x (range 256.448 -> 1.0x.1.75x)
    std::uint16_t flicker_cap_u16{5243}; // <= 8% flicker amplitude cap (§19)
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
[[nodiscard]] Result<RuleStack> resolve_rule_stack(std::string_view preset_id, const Seed128& seed);

[[nodiscard]] Blake3Hash compute_identity_hash(const RuleStack& stack);
[[nodiscard]] Blake3Hash compute_gameplay_hash(const RuleStack& stack);
[[nodiscard]] Blake3Hash compute_presentation_hash(const RuleStack& stack);
void recompute_hashes(RuleStack& stack);

// Mutates ONLY PresentationConfig & presentation_hash; identity_hash and gameplay_hash stay bit-identical (§3.8)
void apply_quality_tier(RuleStack& stack, QualityTier tier);
[[nodiscard]] const char* quality_tier_name(QualityTier tier) noexcept;
[[nodiscard]] JsonValue input_bindings_to_json(const InputBindings& b);
[[nodiscard]] Result<InputBindings> parse_input_bindings_json(std::string_view json_text);
[[nodiscard]] Result<void> apply_rule_overrides_toml(RuleStack& stack, std::string_view toml_text);
[[nodiscard]] JsonValue rule_stack_to_json(const RuleStack& stack);

} // namespace islwe::config
