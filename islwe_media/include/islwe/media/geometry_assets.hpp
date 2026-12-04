#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::media::geometry {

enum class AssetFamily : std::uint8_t {
    Manufactured = 0,
    Geological = 1,
    Plant = 2,
    Creature = 3,
    Cloth = 4,
    Damaged = 5,
};

struct MeshVertex {
    Vec3Mm p{};
    std::int32_t nx_q16{0};
    std::int32_t ny_q16{65536};
    std::int32_t nz_q16{0};
    std::int32_t u_q16{0};
    std::int32_t v_q16{0};
    std::array<std::uint8_t, 4> bone_idx{0, 0, 0, 0};
    std::array<std::uint16_t, 4> bone_w_u16{65535, 0, 0, 0}; // Strictly sums to 65535 (§13.1)
    float r{0.7f}, g{0.7f}, b{0.7f};
    float emissive{0.0f};
};

struct SemanticAnchor {
    std::string name;
    Vec3Mm pos_mm{};
};

struct SubjectRecipeId {
    AssetFamily family{AssetFamily::Manufactured};
    std::string_view subject_id;
    std::string_view display_name;
};

struct ProceduralMesh {
    AssetFamily family{AssetFamily::Manufactured};
    std::string subject_id;
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<SemanticAnchor> anchors;
    float max_emissive{0.0f};
    std::uint8_t default_material_class{0};

    [[nodiscard]] std::string to_obj_string() const;
    [[nodiscard]] bool verify_bone_weight_sums() const noexcept;
};

// Returns all canonical addressable (AssetFamily, subject_id) recipes (§13.2)
[[nodiscard]] const std::vector<SubjectRecipeId>& canonical_subject_recipes();
[[nodiscard]] const char* asset_family_name(AssetFamily f) noexcept;

// Deterministically compiles any canonical 3D subject from WorldKey + (family, subject_id)
[[nodiscard]] Result<ProceduralMesh> compile_subject_mesh(const WorldKey& key,
                                                          AssetFamily family,
                                                          std::string_view subject_id,
                                                          std::uint32_t variant = 0);

} // namespace islwe::media::geometry
