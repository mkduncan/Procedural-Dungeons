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

struct PresentationConfig {
    QualityTier quality_tier{QualityTier::High};
    std::uint32_t shadow_cubemap_size{512};
    bool shadows_enabled{true};
    bool volumetric_dust_enabled{true};
    std::uint32_t max_point_lights{16};
    std::uint32_t max_cached_chunk_meshes{96};
    std::uint32_t pbr_texture_size{128};
    std::string locale{"en"};
    std::uint16_t ui_scale_q8{256};      // 1.0x (range 256..448 -> 1.0x..1.75x)
    std::uint16_t flicker_cap_u16{5243}; // <= 8% flicker amplitude cap (§19)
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

[[nodiscard]] std::vector<std::string_view> list_rule_presets() noexcept;
[[nodiscard]] bool is_valid_rule_preset(std::string_view preset_id) noexcept;
[[nodiscard]] Result<RuleStack> resolve_rule_stack(std::string_view preset_id, const Seed128& seed);

[[nodiscard]] Blake3Hash compute_identity_hash(const RuleStack& stack);
[[nodiscard]] Blake3Hash compute_gameplay_hash(const RuleStack& stack);
[[nodiscard]] Blake3Hash compute_presentation_hash(const RuleStack& stack);
void recompute_hashes(RuleStack& stack);

// Mutates ONLY PresentationConfig & presentation_hash; identity_hash and gameplay_hash stay bit-identical (§3.8)
void apply_quality_tier(RuleStack& stack, QualityTier tier);
[[nodiscard]] const char* quality_tier_name(QualityTier tier) noexcept;
[[nodiscard]] JsonValue rule_stack_to_json(const RuleStack& stack);

} // namespace islwe::config
