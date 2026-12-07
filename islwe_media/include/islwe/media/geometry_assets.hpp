#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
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

enum class CsgOp : std::uint8_t {
    Union = 0,
    Subtract = 1,
    Chamfer = 2,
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

struct QuadMesh {
    std::vector<std::array<float, 3>> verts;
    std::vector<std::array<std::uint32_t, 4>> quads;
};

struct PackedRect {
    std::uint32_t id{0};
    float x{0.0f}, y{0.0f}, w{0.0f}, h{0.0f};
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

// Required §13.1 Geometry Solvers (AP6-A1..A4, AP6-C24)
using HermiteSdfFn = std::function<float(float x, float y, float z)>; // < 0 inside solid, > 0 outside
[[nodiscard]] float csg_eval(CsgOp op, float da, float db, float chamfer_r = 0.0f) noexcept;
[[nodiscard]] ProceduralMesh dual_contour_csg(const HermiteSdfFn& sdf, std::array<float, 3> bmin,
                                              std::array<float, 3> bmax, int grid_n, float r, float g, float b,
                                              float em = 0.0f);
[[nodiscard]] QuadMesh subdivide_catmull_clark(const QuadMesh& in);
[[nodiscard]] ProceduralMesh subdivide_loop(const ProceduralMesh& in);
[[nodiscard]] std::vector<PackedRect> pack_skyline_rects(const std::vector<std::array<float, 2>>& sizes,
                                                         float pad = 0.004f);
void unwrap_lscm_and_pack_skyline(ProceduralMesh& mesh);
[[nodiscard]] std::string expand_lsystem_grammar(std::string_view axiom,
                                                 const std::vector<std::pair<char, std::string>>& rules,
                                                 int generations);
void compute_screened_poisson_skinning(ProceduralMesh& mesh, const std::vector<Vec3Mm>& bones,
                                       int iterations = 32);

// Returns all canonical addressable (AssetFamily, subject_id) recipes (§13.2)
[[nodiscard]] const std::vector<SubjectRecipeId>& canonical_subject_recipes();
[[nodiscard]] const char* asset_family_name(AssetFamily f) noexcept;

// Deterministically compiles any canonical 3D subject from WorldKey + (family, subject_id)
[[nodiscard]] Result<ProceduralMesh> compile_subject_mesh(const WorldKey& key, AssetFamily family,
                                                          std::string_view subject_id, std::uint32_t variant = 0);

} // namespace islwe::media::geometry
