#include "islwe/config/config.hpp"

#include <array>

namespace islwe::config {

namespace {

struct PresetDef {
    std::string_view id;
    IdentityConfig identity;
    GameplayConfig gameplay;
};

inline const std::array<PresetDef, 5> kPresets = {{
    {
        "default",
        IdentityConfig{"default", 2, 250, 0, 32768, 32768},
        GameplayConfig{50, 32768, 32768, 32768, true, true, true}
    },
    {
        "hardcore_karst",
        IdentityConfig{"hardcore_karst", 2, 350, 4, 49152, 28672},
        GameplayConfig{50, 49152, 45056, 45056, true, true, true}
    },
    {
        "abyssal_expedition",
        IdentityConfig{"abyssal_expedition", 2, 450, 12, 36864, 49152},
        GameplayConfig{50, 40960, 40960, 49152, true, true, true}
    },
    {
        "peaceful_survey",
        IdentityConfig{"peaceful_survey", 2, 180, -4, 32768, 36864},
        GameplayConfig{50, 12288, 16384, 16384, false, true, true}
    },
    {
        "determinism_reference",
        IdentityConfig{"determinism_reference", 2, 200, 0, 32768, 32768},
        GameplayConfig{50, 32768, 32768, 32768, true, true, true}
    }
}};

} // namespace

std::vector<std::string_view> list_rule_presets() noexcept {
    std::vector<std::string_view> out;
    out.reserve(kPresets.size());
    for (const auto& p : kPresets) out.push_back(p.id);
    return out;
}

bool is_valid_rule_preset(std::string_view preset_id) noexcept {
    for (const auto& p : kPresets) {
        if (p.id == preset_id) return true;
    }
    return false;
}

Result<RuleStack> resolve_rule_stack(std::string_view preset_id, const Seed128& seed) {
    for (const auto& p : kPresets) {
        if (p.id == preset_id) {
            RuleStack s{};
            s.master_seed = seed;
            s.identity = p.identity;
            s.gameplay = p.gameplay;
            apply_quality_tier(s, QualityTier::High);
            recompute_hashes(s);
            return s;
        }
    }
    return std::unexpected(Error{
        FailureKind::InputValidationFailure,
        "Unknown rule preset: " + std::string(preset_id),
        "resolve_rule_stack"
    });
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
    j["fixed_step_ms"] = static_cast<std::int64_t>(stack.gameplay.fixed_step_ms);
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
    j["shadow_cubemap_size"] = static_cast<std::int64_t>(stack.presentation.shadow_cubemap_size);
    j["shadows_enabled"] = stack.presentation.shadows_enabled;
    j["volumetric_dust_enabled"] = stack.presentation.volumetric_dust_enabled;
    j["max_point_lights"] = static_cast<std::int64_t>(stack.presentation.max_point_lights);
    j["max_cached_chunk_meshes"] = static_cast<std::int64_t>(stack.presentation.max_cached_chunk_meshes);
    j["pbr_texture_size"] = static_cast<std::int64_t>(stack.presentation.pbr_texture_size);
    j["locale"] = stack.presentation.locale;
    j["ui_scale_q8"] = static_cast<std::int64_t>(stack.presentation.ui_scale_q8);
    j["flicker_cap_u16"] = static_cast<std::int64_t>(stack.presentation.flicker_cap_u16);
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
        stack.presentation.shadow_cubemap_size = 1;
        stack.presentation.shadows_enabled = false;
        stack.presentation.volumetric_dust_enabled = false;
        stack.presentation.max_point_lights = 8;
        stack.presentation.max_cached_chunk_meshes = 48;
        stack.presentation.pbr_texture_size = 64;
        break;
    case QualityTier::Medium:
        stack.presentation.shadow_cubemap_size = 256;
        stack.presentation.shadows_enabled = true;
        stack.presentation.volumetric_dust_enabled = true;
        stack.presentation.max_point_lights = 12;
        stack.presentation.max_cached_chunk_meshes = 64;
        stack.presentation.pbr_texture_size = 64;
        break;
    case QualityTier::High:
        stack.presentation.shadow_cubemap_size = 512;
        stack.presentation.shadows_enabled = true;
        stack.presentation.volumetric_dust_enabled = true;
        stack.presentation.max_point_lights = 16;
        stack.presentation.max_cached_chunk_meshes = 96;
        stack.presentation.pbr_texture_size = 128;
        break;
    case QualityTier::Ultra:
        stack.presentation.shadow_cubemap_size = 1024;
        stack.presentation.shadows_enabled = true;
        stack.presentation.volumetric_dust_enabled = true;
        stack.presentation.max_point_lights = 16;
        stack.presentation.max_cached_chunk_meshes = 96;
        stack.presentation.pbr_texture_size = 128;
        break;
    }
    // Mutate ONLY presentation_hash; identity_hash and gameplay_hash are untouched
    stack.presentation_hash = compute_presentation_hash(stack);
}

const char* quality_tier_name(QualityTier tier) noexcept {
    switch (tier) {
    case QualityTier::Low:    return "Low";
    case QualityTier::Medium: return "Medium";
    case QualityTier::High:   return "High";
    case QualityTier::Ultra:  return "Ultra";
    }
    return "High";
}

JsonValue rule_stack_to_json(const RuleStack& stack) {
    JsonValue j = JsonValue::object();
    j["preset_id"] = stack.identity.preset_id;
    j["quality_tier"] = quality_tier_name(stack.presentation.quality_tier);
    j["identity_hash"] = hex_encode(stack.identity_hash);
    j["gameplay_hash"] = hex_encode(stack.gameplay_hash);
    j["presentation_hash"] = hex_encode(stack.presentation_hash);
    return j;
}

} // namespace islwe::config
