#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/geometry/surface_nets.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace islwe::geometry {

enum class OpeningClass : std::uint8_t {
    AuthorizedPortal = 0,
    StreamingBoundary = 1,
    UnexpectedLeak = 2,
    MalformedSurface = 3,
};

struct AuthorizedPortalSpec {
    AabbMm bounds_mm{};
    std::uint8_t face_id{0};
};

struct OpeningClassification {
    OpeningClass kind{OpeningClass::UnexpectedLeak};
    AabbMm bounds_mm{};
    std::uint32_t edge_or_voxel_count{0};
};

struct MeshVerificationReport {
    std::uint32_t vertex_count{0};
    std::uint32_t triangle_count{0};
    std::uint32_t non_manifold_edges{0};
    std::uint32_t open_boundary_edges{0};
    std::uint32_t non_manifold_vertices{0};
    std::uint32_t degenerate_triangles{0};
    std::uint32_t self_intersecting_pairs{0};
    std::uint32_t authorized_portal_openings{0};
    std::uint32_t streaming_boundary_openings{0};
    std::uint32_t unexpected_leaks{0};
    std::uint32_t malformed_surface_faults{0};
    bool flood_fill_checked{false};
    bool flood_fill_agreed{true};
    std::vector<OpeningClassification> openings;

    [[nodiscard]] bool ok() const noexcept {
        return non_manifold_edges == 0u && non_manifold_vertices == 0u && degenerate_triangles == 0u &&
               self_intersecting_pairs == 0u && unexpected_leaks == 0u && malformed_surface_faults == 0u &&
               flood_fill_agreed;
    }
};

// Conservative Enclosure & Portal Leak Verifier (UNI-MESH-001..003, §7.2 #4):
// Verifies oriented half-edge 2-manifoldness, cyclic single-fan vertex links, zero degenerate/self-intersecting
// triangles, and classifies all open boundary components into AuthorizedPortal / StreamingBoundary / UnexpectedLeak.
[[nodiscard]] MeshVerificationReport
verify_mesh_manifold_and_enclosure(const SurfaceNetMesh& mesh, const AabbMm& domain_mm,
                                   std::span<const AuthorizedPortalSpec> authorized_portals = {},
                                   bool allow_streaming_boundary = false, std::int64_t portal_tolerance_mm = 2048LL);

// 6-Neighbor Conservative Voxel Flood-Fill Agreement (UNI-MESH-004, §7.2 #4):
// Flood-fills open void (field_fn > 0) within domain_mm from seed_void_mm at voxel_mm resolution and asserts zero
// domain boundary exits outside declared AuthorizedPortals.
void verify_conservative_voxel_enclosure(const AabbMm& domain_mm, std::int64_t voxel_mm, const SurfaceFieldFn& field_fn,
                                         Vec3Mm seed_void_mm, std::span<const AuthorizedPortalSpec> authorized_portals,
                                         bool allow_streaming_boundary, MeshVerificationReport& report,
                                         std::int64_t portal_tolerance_mm = 2048LL);

} // namespace islwe::geometry
