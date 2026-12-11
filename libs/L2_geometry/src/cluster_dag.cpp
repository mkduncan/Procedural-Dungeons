#include "islwe/geometry/cluster_dag.hpp"

#include <meshoptimizer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <unordered_map>

namespace islwe::geometry {

namespace {

inline void init_bounds_aabb_and_cone(ClusterBounds& b, std::span<const std::uint32_t> mv,
                                      std::span<const std::uint8_t> mt, std::span<const ClusterVertexQuantized> verts,
                                      const meshopt_Bounds& mb) noexcept {
    std::copy_n(mb.center, 3, b.center);
    b.radius = mb.radius;
    std::copy_n(mb.cone_apex, 3, b.cone_apex);
    std::copy_n(mb.cone_axis, 3, b.cone_axis);
    b.cone_cutoff = mb.cone_cutoff;

    bool first = true;
    for (const std::uint8_t li : mt) {
        const auto& v = verts[mv[li]];
        const float px = static_cast<float>(v.x_mm) * 0.001f;
        const float py = static_cast<float>(v.y_mm) * 0.001f;
        const float pz = static_cast<float>(v.z_mm) * 0.001f;
        if (first) {
            b.aabb_min[0] = b.aabb_max[0] = px;
            b.aabb_min[1] = b.aabb_max[1] = py;
            b.aabb_min[2] = b.aabb_max[2] = pz;
            first = false;
        } else {
            b.aabb_min[0] = std::min(b.aabb_min[0], px);
            b.aabb_min[1] = std::min(b.aabb_min[1], py);
            b.aabb_min[2] = std::min(b.aabb_min[2], pz);
            b.aabb_max[0] = std::max(b.aabb_max[0], px);
            b.aabb_max[1] = std::max(b.aabb_max[1], py);
            b.aabb_max[2] = std::max(b.aabb_max[2], pz);
        }
    }
}

inline ClusterBounds merge_cluster_bounds(std::span<const ClusterNode> nodes,
                                          std::span<const std::uint32_t> child_ids) noexcept {
    ClusterBounds out{};
    if (child_ids.empty()) return out;

    const ClusterBounds& first_b = nodes[child_ids[0]].self_cut_bounds;
    out = first_b;
    for (std::size_t i = 1; i < child_ids.size(); ++i) {
        const ClusterBounds& cb = nodes[child_ids[i]].self_cut_bounds;
        for (int a = 0; a < 3; ++a) {
            out.aabb_min[a] = std::min(out.aabb_min[a], cb.aabb_min[a]);
            out.aabb_max[a] = std::max(out.aabb_max[a], cb.aabb_max[a]);
        }
        const double dx = static_cast<double>(cb.center[0]) - static_cast<double>(out.center[0]);
        const double dy = static_cast<double>(cb.center[1]) - static_cast<double>(out.center[1]);
        const double dz = static_cast<double>(cb.center[2]) - static_cast<double>(out.center[2]);
        const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        const double r0 = static_cast<double>(out.radius);
        const double r1 = static_cast<double>(cb.radius);
        if (d + r1 <= r0) {
            // out already encloses cb
        } else if (d + r0 <= r1) {
            out.center[0] = cb.center[0];
            out.center[1] = cb.center[1];
            out.center[2] = cb.center[2];
            out.radius = cb.radius;
        } else if (d > 1e-7) {
            const double new_r = 0.5 * (d + r0 + r1);
            const double t = (new_r - r0) / d;
            out.center[0] = static_cast<float>(static_cast<double>(out.center[0]) + dx * t);
            out.center[1] = static_cast<float>(static_cast<double>(out.center[1]) + dy * t);
            out.center[2] = static_cast<float>(static_cast<double>(out.center[2]) + dz * t);
            out.radius = static_cast<float>(new_r * 1.0005 + 1e-4);
        } else {
            out.radius = static_cast<float>(std::max(r0, r1) + d + 1e-4);
        }
    }
    return out;
}

inline void append_u32_le(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    for (int i = 0; i < 4; ++i)
        buf.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu));
}

inline void append_i32_le(std::vector<std::uint8_t>& buf, std::int32_t v) {
    append_u32_le(buf, static_cast<std::uint32_t>(v));
}

inline void append_i64_le(std::vector<std::uint8_t>& buf, std::int64_t v) {
    const auto u = static_cast<std::uint64_t>(v);
    for (int i = 0; i < 8; ++i)
        buf.push_back(static_cast<std::uint8_t>((u >> (i * 8)) & 0xFFull));
}

// Build hierarchical DAG from an already-populated vertex table and per-material leaf triangle lists
void build_hierarchy_from_vertices(ClusterDag& dag,
                                   const std::map<std::uint16_t, std::vector<std::uint32_t>>& tris_by_mat,
                                   const ClusterDagBuildOptions& opts) {
    const std::size_t v_cnt = dag.vertices.size();
    if (v_cnt == 0u || tris_by_mat.empty()) {
        dag.dag_hash = compute_cluster_dag_hash(dag);
        return;
    }

    std::vector<float> pos_m(v_cnt * 3u);
    std::vector<float> nrm_attr(v_cnt * 3u);
    std::vector<std::uint8_t> is_seam_vertex(v_cnt, 0u);
    for (std::size_t i = 0; i < v_cnt; ++i) {
        const auto& v = dag.vertices[i];
        pos_m[i * 3u + 0u] = static_cast<float>(v.x_mm) * 0.001f;
        pos_m[i * 3u + 1u] = static_cast<float>(v.y_mm) * 0.001f;
        pos_m[i * 3u + 2u] = static_cast<float>(v.z_mm) * 0.001f;
        nrm_attr[i * 3u + 0u] = v.nx;
        nrm_attr[i * 3u + 1u] = v.ny;
        nrm_attr[i * 3u + 2u] = v.nz;
        if (opts.lock_chunk_seams && (v.flags & kClusterVertexSeamLocked) != 0u) {
            is_seam_vertex[i] = 1u;
        }
    }

    auto emit_meshlets = [&](std::span<const std::uint32_t> tri_indices, std::uint32_t lod_level, std::uint16_t mat_id,
                             float self_err_m, const ClusterBounds* override_cut_bounds,
                             std::vector<std::uint32_t>& out_cluster_ids) {
        if (tri_indices.size() < 3u) return;

        std::vector<unsigned int> opt_idx(tri_indices.size());
        meshopt_optimizeVertexCache(opt_idx.data(), tri_indices.data(), tri_indices.size(), v_cnt);

        const std::size_t max_meshlets =
            meshopt_buildMeshletsBound(opt_idx.size(), kClusterMaxVertices, kClusterMaxTriangles);
        std::vector<meshopt_Meshlet> meshlets(max_meshlets);
        std::vector<unsigned int> mlet_verts(opt_idx.size());
        std::vector<unsigned char> mlet_tris(opt_idx.size());

        const std::size_t mlet_count = meshopt_buildMeshlets(
            meshlets.data(), mlet_verts.data(), mlet_tris.data(), opt_idx.data(), opt_idx.size(), pos_m.data(), v_cnt,
            sizeof(float) * 3u, kClusterMaxVertices, kClusterMaxTriangles, 0.25f);

        for (std::size_t mi = 0; mi < mlet_count; ++mi) {
            const meshopt_Meshlet& m = meshlets[mi];
            if (m.triangle_count == 0u || m.vertex_count == 0u) continue;

            meshopt_optimizeMeshlet(&mlet_verts[m.vertex_offset], &mlet_tris[m.triangle_offset], m.triangle_count,
                                    m.vertex_count);

            const meshopt_Bounds mb =
                meshopt_computeMeshletBounds(&mlet_verts[m.vertex_offset], &mlet_tris[m.triangle_offset],
                                             m.triangle_count, pos_m.data(), v_cnt, sizeof(float) * 3u);

            const auto cid = static_cast<std::uint32_t>(dag.clusters.size());
            ClusterNode cn{};
            cn.cluster_id = cid;
            cn.lod_level = lod_level;
            cn.mat_id = mat_id;
            cn.vertex_offset = static_cast<std::uint32_t>(dag.meshlet_vertices.size());
            cn.vertex_count = m.vertex_count;
            cn.index_offset = static_cast<std::uint32_t>(dag.local_indices.size());
            cn.triangle_count = m.triangle_count;
            cn.self_error_m = self_err_m;
            cn.parent_error_m = 1e30f;

            const auto vo = static_cast<std::ptrdiff_t>(m.vertex_offset);
            const auto vc = static_cast<std::ptrdiff_t>(m.vertex_count);
            const auto to = static_cast<std::ptrdiff_t>(m.triangle_offset);
            const auto tc3 = static_cast<std::ptrdiff_t>(m.triangle_count) * 3;
            dag.meshlet_vertices.insert(dag.meshlet_vertices.end(), mlet_verts.begin() + vo,
                                        mlet_verts.begin() + vo + vc);
            dag.local_indices.insert(dag.local_indices.end(), mlet_tris.begin() + to, mlet_tris.begin() + to + tc3);

            init_bounds_aabb_and_cone(
                cn.bounds,
                std::span<const std::uint32_t>(dag.meshlet_vertices.data() + cn.vertex_offset, cn.vertex_count),
                std::span<const std::uint8_t>(dag.local_indices.data() + cn.index_offset,
                                              static_cast<std::size_t>(cn.triangle_count) * 3u),
                dag.vertices, mb);
            cn.self_cut_bounds = override_cut_bounds ? *override_cut_bounds : cn.bounds;
            cn.parent_cut_bounds = cn.self_cut_bounds;

            dag.clusters.push_back(std::move(cn));
            out_cluster_ids.push_back(cid);
        }
    };

    // Build leaf (LOD 0) clusters partitioned per material ID
    std::map<std::uint16_t, std::vector<std::uint32_t>> frontier_by_mat;
    for (const auto& [mat_id, mat_tris] : tris_by_mat) {
        std::vector<std::uint32_t> leaves;
        emit_meshlets(mat_tris, 0u, mat_id, 0.0f, nullptr, leaves);
        if (!leaves.empty()) {
            dag.leaf_cluster_count += static_cast<std::uint32_t>(leaves.size());
            frontier_by_mat[mat_id] = std::move(leaves);
        }
    }

    // Helper to extract global index buffer of a cluster
    auto append_cluster_global_indices = [&](std::uint32_t cid, std::vector<unsigned int>& out_idx) {
        const ClusterNode& cn = dag.clusters[cid];
        const std::size_t tri_idx_cnt = static_cast<std::size_t>(cn.triangle_count) * 3u;
        for (std::size_t k = 0; k < tri_idx_cnt; ++k) {
            const std::uint8_t li = dag.local_indices[cn.index_offset + k];
            out_idx.push_back(dag.meshlet_vertices[cn.vertex_offset + li]);
        }
    };

    std::vector<unsigned int> frontier_cluster_idx;
    std::vector<unsigned int> frontier_cluster_counts;
    std::vector<unsigned int> partition_ids;
    std::vector<std::uint16_t> vertex_ext_ref(v_cnt, 0u);
    std::vector<unsigned char> vertex_locks(v_cnt, 0u);
    constexpr float kAttrWeights[3] = {0.08f, 0.08f, 0.08f};

    for (std::uint32_t lod = 0u; lod < opts.max_lod_levels; ++lod) {
        bool any_progress_this_lod = false;
        std::map<std::uint16_t, std::vector<std::uint32_t>> next_frontier_by_mat;

        for (auto& [mat_id, frontier] : frontier_by_mat) {
            if (frontier.size() < 2u) {
                next_frontier_by_mat[mat_id] = frontier;
                continue;
            }

            // Partition frontier clusters into spatially coherent 4..8 sibling groups via meshopt_partitionClusters
            const std::size_t c_cnt = frontier.size();
            partition_ids.resize(c_cnt);
            std::size_t num_parts = 1u;
            if (c_cnt <= std::max<std::uint32_t>(2u, opts.target_group_size + opts.target_group_size / 3u)) {
                std::fill(partition_ids.begin(), partition_ids.end(), 0u);
            } else {
                frontier_cluster_idx.clear();
                frontier_cluster_counts.resize(c_cnt);
                for (std::size_t i = 0; i < c_cnt; ++i) {
                    const std::size_t before = frontier_cluster_idx.size();
                    append_cluster_global_indices(frontier[i], frontier_cluster_idx);
                    frontier_cluster_counts[i] = static_cast<unsigned int>(frontier_cluster_idx.size() - before);
                }
                num_parts =
                    meshopt_partitionClusters(partition_ids.data(), frontier_cluster_idx.data(),
                                              frontier_cluster_idx.size(), frontier_cluster_counts.data(), c_cnt,
                                              pos_m.data(), v_cnt, sizeof(float) * 3u, opts.target_group_size);
            }

            std::vector<std::vector<std::uint32_t>> groups_clusters(num_parts);
            for (std::size_t i = 0; i < c_cnt; ++i) {
                groups_clusters[partition_ids[i]].push_back(frontier[i]);
            }

            // Merge any tiny singleton group into its nearest neighbor group if possible
            for (std::size_t gi = 0; gi < groups_clusters.size(); ++gi) {
                if (groups_clusters[gi].size() == 1u && groups_clusters.size() >= 2u) {
                    const std::size_t dst = (gi + 1u < groups_clusters.size()) ? (gi + 1u) : (gi - 1u);
                    if (dst != gi && groups_clusters[dst].size() <= 7u) {
                        groups_clusters[dst].push_back(groups_clusters[gi][0]);
                        groups_clusters[gi].clear();
                    }
                }
            }

            // Count frontier-wide cluster references per vertex to detect outer group boundaries
            std::fill(vertex_ext_ref.begin(), vertex_ext_ref.end(), std::uint16_t{0u});
            for (const std::uint32_t cid : frontier) {
                const ClusterNode& cn = dag.clusters[cid];
                for (std::uint32_t vi = 0; vi < cn.vertex_count; ++vi) {
                    const std::uint32_t gv = dag.meshlet_vertices[cn.vertex_offset + vi];
                    ++vertex_ext_ref[gv];
                }
            }

            for (auto& g_children : groups_clusters) {
                if (g_children.empty()) continue;
                if (g_children.size() < 2u) {
                    next_frontier_by_mat[mat_id].push_back(g_children[0]);
                    continue;
                }

                // Lock outer group boundary vertices (shared with sibling groups) & locked chunk-seam vertices
                std::vector<unsigned int> group_indices;
                std::vector<std::uint32_t> touched_verts;
                for (const std::uint32_t cid : g_children) {
                    append_cluster_global_indices(cid, group_indices);
                    const ClusterNode& cn = dag.clusters[cid];
                    for (std::uint32_t vi = 0; vi < cn.vertex_count; ++vi) {
                        const std::uint32_t gv = dag.meshlet_vertices[cn.vertex_offset + vi];
                        if (vertex_ext_ref[gv] > 0u) {
                            --vertex_ext_ref[gv];
                            touched_verts.push_back(gv);
                        }
                    }
                }
                for (const std::uint32_t gv : touched_verts) {
                    vertex_locks[gv] = (vertex_ext_ref[gv] > 0u || is_seam_vertex[gv] != 0u)
                                           ? static_cast<unsigned char>(meshopt_SimplifyVertex_Lock)
                                           : static_cast<unsigned char>(0u);
                }
                // Restore frontier reference counts for remaining groups
                for (const std::uint32_t cid : g_children) {
                    const ClusterNode& cn = dag.clusters[cid];
                    for (std::uint32_t vi = 0; vi < cn.vertex_count; ++vi) {
                        ++vertex_ext_ref[dag.meshlet_vertices[cn.vertex_offset + vi]];
                    }
                }

                const std::size_t raw_idx_cnt = group_indices.size();
                const std::size_t target_idx_cnt = std::max<std::size_t>(3u, ((raw_idx_cnt / 2u) / 3u) * 3u);
                std::vector<unsigned int> simp_indices(raw_idx_cnt);
                float raw_err_m = 0.0f;
                const std::size_t simp_cnt = meshopt_simplifyWithAttributes(
                    simp_indices.data(), group_indices.data(), raw_idx_cnt, pos_m.data(), v_cnt, sizeof(float) * 3u,
                    nrm_attr.data(), sizeof(float) * 3u, kAttrWeights, 3u, vertex_locks.data(), target_idx_cnt, 100.0f,
                    meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute, &raw_err_m);
                simp_indices.resize(simp_cnt);

                for (const std::uint32_t gv : touched_verts) {
                    vertex_locks[gv] = 0u;
                }

                if (simp_cnt == 0u || simp_cnt >= raw_idx_cnt) {
                    for (const std::uint32_t cid : g_children) {
                        next_frontier_by_mat[mat_id].push_back(cid);
                    }
                    continue;
                }

                // Compute group error strictly > max(child.self_error_m) and group bounds enclosing children (§7.3 #2)
                float max_child_err = 0.0f;
                for (const std::uint32_t cid : g_children) {
                    max_child_err = std::max(max_child_err, dag.clusters[cid].self_error_m);
                }
                const float safe_raw_err = std::isfinite(raw_err_m) ? std::max(raw_err_m, 0.0f) : 0.05f;
                const float group_err_m =
                    std::max(max_child_err * 1.0001f, max_child_err + std::max(safe_raw_err, 0.005f));
                const ClusterBounds group_bounds = merge_cluster_bounds(dag.clusters, g_children);

                std::vector<std::uint32_t> parent_ids;
                emit_meshlets(simp_indices, lod + 1u, mat_id, group_err_m, &group_bounds, parent_ids);
                if (parent_ids.empty()) {
                    for (const std::uint32_t cid : g_children) {
                        next_frontier_by_mat[mat_id].push_back(cid);
                    }
                    continue;
                }

                const auto gid = static_cast<std::uint32_t>(dag.groups.size());
                ClusterGroup cg{};
                cg.group_id = gid;
                cg.lod_level = lod;
                cg.mat_id = mat_id;
                cg.group_bounds = group_bounds;
                cg.group_error_m = group_err_m;
                cg.child_cluster_ids = g_children;
                cg.parent_cluster_ids = parent_ids;

                for (const std::uint32_t cid : g_children) {
                    ClusterNode& child = dag.clusters[cid];
                    child.group_id = gid;
                    child.parent_cut_bounds = group_bounds;
                    child.parent_error_m = group_err_m;
                    child.parent_cluster_ids = parent_ids;
                }
                for (const std::uint32_t pid : parent_ids) {
                    dag.clusters[pid].child_cluster_ids = g_children;
                    next_frontier_by_mat[mat_id].push_back(pid);
                }
                dag.groups.push_back(std::move(cg));
                any_progress_this_lod = true;
            }
        }

        if (!any_progress_this_lod) break;
        dag.max_lod_level = lod + 1u;
        frontier_by_mat = std::move(next_frontier_by_mat);
    }

    for (const auto& cn : dag.clusters) {
        if (cn.parent_cluster_ids.empty()) {
            ++dag.root_cluster_count;
        }
    }
    dag.dag_hash = compute_cluster_dag_hash(dag);
}

[[nodiscard]] double projected_error_px(const ClusterBounds& bounds, float err_m, const DagCutView& view) noexcept {
    if (err_m >= 1e29f) return 1e30;
    const double dx = static_cast<double>(bounds.center[0]) - view.cam_x;
    const double dy = static_cast<double>(bounds.center[1]) - view.cam_y;
    const double dz = static_cast<double>(bounds.center[2]) - view.cam_z;
    const double dist = std::max(0.05, std::sqrt(dx * dx + dy * dy + dz * dz) - static_cast<double>(bounds.radius));
    return (static_cast<double>(err_m) / dist) * view.proj_scale_px;
}

} // namespace

ClusterDag build_cluster_dag(const SurfaceNetMesh& mesh, const ClusterDagBuildOptions& opts) {
    ClusterDag dag{};
    dag.origin_coord = mesh.chunk;
    if (mesh.vertices.empty() || mesh.indices.size() < 3u) {
        dag.dag_hash = compute_cluster_dag_hash(dag);
        return dag;
    }

    // Convert vertices to integer-mm quantized representation & mark chunk-seam / domain boundary vertices
    struct QKey {
        std::int32_t x, y, z;
        std::int32_t qnx, qny, qnz;
        std::uint16_t mat_id;
        bool operator==(const QKey& o) const noexcept {
            return x == o.x && y == o.y && z == o.z && qnx == o.qnx && qny == o.qny && qnz == o.qnz &&
                   mat_id == o.mat_id;
        }
    };
    struct QKeyHash {
        std::size_t operator()(const QKey& k) const noexcept {
            std::uint64_t h = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.x)) * 0x9E3779B97F4A7C15ull) ^
                              (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.y)) * 0xBF58476D1CE4E5B9ull) ^
                              (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.z)) * 0x94D049BB133111EBull) ^
                              static_cast<std::uint64_t>(k.mat_id);
            h ^= h >> 30;
            return static_cast<std::size_t>(h);
        }
    };

    const std::int32_t seam_hi_mm =
        static_cast<std::int32_t>(std::llround(static_cast<double>(opts.seam_boundary_m) * 1000.0));
    const std::int32_t seam_eps_mm =
        static_cast<std::int32_t>(std::llround(static_cast<double>(opts.seam_eps_m) * 1000.0));

    std::unordered_map<QKey, std::uint32_t, QKeyHash> vmap;
    vmap.reserve(mesh.vertices.size());
    std::vector<std::uint32_t> remap(mesh.vertices.size());

    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto& v = mesh.vertices[i];
        const auto x_mm = static_cast<std::int32_t>(std::llround(static_cast<double>(v.x) * 1000.0));
        const auto y_mm = static_cast<std::int32_t>(std::llround(static_cast<double>(v.y) * 1000.0));
        const auto z_mm = static_cast<std::int32_t>(std::llround(static_cast<double>(v.z) * 1000.0));
        const auto qnx = static_cast<std::int32_t>(std::llround(static_cast<double>(v.nx) * 32767.0));
        const auto qny = static_cast<std::int32_t>(std::llround(static_cast<double>(v.ny) * 32767.0));
        const auto qnz = static_cast<std::int32_t>(std::llround(static_cast<double>(v.nz) * 32767.0));
        const QKey qk{x_mm, y_mm, z_mm, qnx, qny, qnz, v.mat_id};
        auto [it, inserted] = vmap.emplace(qk, static_cast<std::uint32_t>(dag.vertices.size()));
        if (inserted) {
            ClusterVertexQuantized qv{};
            qv.x_mm = x_mm;
            qv.y_mm = y_mm;
            qv.z_mm = z_mm;
            qv.nx = v.nx;
            qv.ny = v.ny;
            qv.nz = v.nz;
            qv.mat_id = v.mat_id;
            qv.ao_u8 = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::llround(v.ao * 255.0f)), 0, 255));
            const bool near_seam = (std::abs(x_mm) <= seam_eps_mm || std::abs(x_mm - seam_hi_mm) <= seam_eps_mm ||
                                    std::abs(y_mm) <= seam_eps_mm || std::abs(y_mm - seam_hi_mm) <= seam_eps_mm ||
                                    std::abs(z_mm) <= seam_eps_mm || std::abs(z_mm - seam_hi_mm) <= seam_eps_mm);
            qv.flags = near_seam ? kClusterVertexSeamLocked : 0u;
            dag.vertices.push_back(qv);
        }
        remap[i] = it->second;
    }

    std::map<std::uint16_t, std::vector<std::uint32_t>> tris_by_mat;
    const std::size_t tri_cnt = mesh.indices.size() / 3u;
    for (std::size_t ti = 0; ti < tri_cnt; ++ti) {
        const std::uint32_t i0 = remap[mesh.indices[ti * 3u + 0u]];
        const std::uint32_t i1 = remap[mesh.indices[ti * 3u + 1u]];
        const std::uint32_t i2 = remap[mesh.indices[ti * 3u + 2u]];
        if (i0 == i1 || i1 == i2 || i2 == i0) continue;
        const std::uint16_t mid = dag.vertices[i0].mat_id;
        auto& dst = tris_by_mat[mid];
        dst.push_back(i0);
        dst.push_back(i1);
        dst.push_back(i2);
    }

    build_hierarchy_from_vertices(dag, tris_by_mat, opts);
    return dag;
}

ClusterDag merge_chunk_dags_to_region_dag(std::span<const ClusterDag> chunk_dags, const ClusterDagBuildOptions& opts) {
    ClusterDag region_dag{};
    if (chunk_dags.empty()) {
        region_dag.dag_hash = compute_cluster_dag_hash(region_dag);
        return region_dag;
    }

    ChunkCoord3D min_c = chunk_dags[0].origin_coord;
    ChunkCoord3D max_c = chunk_dags[0].origin_coord;
    for (const auto& cd : chunk_dags) {
        min_c.x = std::min(min_c.x, cd.origin_coord.x);
        min_c.y = std::min(min_c.y, cd.origin_coord.y);
        min_c.z = std::min(min_c.z, cd.origin_coord.z);
        max_c.x = std::max(max_c.x, cd.origin_coord.x);
        max_c.y = std::max(max_c.y, cd.origin_coord.y);
        max_c.z = std::max(max_c.z, cd.origin_coord.z);
    }
    region_dag.origin_coord = min_c;

    const std::int64_t extent_x_mm = (max_c.x - min_c.x + 1LL) * kChunkExtentMm;
    const std::int64_t extent_y_mm = (max_c.y - min_c.y + 1LL) * kChunkExtentMm;
    const std::int64_t extent_z_mm = (max_c.z - min_c.z + 1LL) * kChunkExtentMm;
    const std::int64_t eps_mm = static_cast<std::int64_t>(std::llround(static_cast<double>(opts.seam_eps_m) * 1000.0));

    struct RKey {
        std::int32_t x, y, z;
        std::uint16_t mat_id;
        bool operator==(const RKey& o) const noexcept { return x == o.x && y == o.y && z == o.z && mat_id == o.mat_id; }
    };
    struct RKeyHash {
        std::size_t operator()(const RKey& k) const noexcept {
            std::uint64_t h = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.x)) * 0x9E3779B97F4A7C15ull) ^
                              (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.y)) * 0xBF58476D1CE4E5B9ull) ^
                              (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.z)) * 0x94D049BB133111EBull) ^
                              static_cast<std::uint64_t>(k.mat_id);
            h ^= h >> 30;
            return static_cast<std::size_t>(h);
        }
    };

    std::unordered_map<RKey, std::uint32_t, RKeyHash> welded;
    std::map<std::uint16_t, std::vector<std::uint32_t>> tris_by_mat;

    for (const auto& cd : chunk_dags) {
        const std::int64_t ox = (cd.origin_coord.x - min_c.x) * kChunkExtentMm;
        const std::int64_t oy = (cd.origin_coord.y - min_c.y) * kChunkExtentMm;
        const std::int64_t oz = (cd.origin_coord.z - min_c.z) * kChunkExtentMm;
        std::vector<std::uint32_t> local_to_region(cd.vertices.size());
        for (std::size_t vi = 0; vi < cd.vertices.size(); ++vi) {
            const auto& v = cd.vertices[vi];
            const auto rx = static_cast<std::int32_t>(ox + v.x_mm);
            const auto ry = static_cast<std::int32_t>(oy + v.y_mm);
            const auto rz = static_cast<std::int32_t>(oz + v.z_mm);
            const RKey rk{rx, ry, rz, v.mat_id};
            auto [it, inserted] = welded.emplace(rk, static_cast<std::uint32_t>(region_dag.vertices.size()));
            if (inserted) {
                ClusterVertexQuantized nv = v;
                nv.x_mm = rx;
                nv.y_mm = ry;
                nv.z_mm = rz;
                // Unlock interior shared seams; lock only outer Region perimeter vertices
                const bool outer = (std::llabs(static_cast<long long>(rx)) <= eps_mm ||
                                    std::llabs(static_cast<long long>(extent_x_mm - rx)) <= eps_mm ||
                                    std::llabs(static_cast<long long>(ry)) <= eps_mm ||
                                    std::llabs(static_cast<long long>(extent_y_mm - ry)) <= eps_mm ||
                                    std::llabs(static_cast<long long>(rz)) <= eps_mm ||
                                    std::llabs(static_cast<long long>(extent_z_mm - rz)) <= eps_mm);
                nv.flags = outer ? kClusterVertexSeamLocked : 0u;
                region_dag.vertices.push_back(nv);
            }
            local_to_region[vi] = it->second;
        }
        // Extract each leaf LOD0 cluster's triangles into Region leaf pool
        for (const auto& cn : cd.clusters) {
            if (cn.lod_level != 0u) continue;
            auto& dst = tris_by_mat[cn.mat_id];
            for (std::uint32_t t = 0; t < cn.triangle_count; ++t) {
                const std::uint32_t b = cn.index_offset + t * 3u;
                const std::uint32_t g0 =
                    local_to_region[cd.meshlet_vertices[cn.vertex_offset + cd.local_indices[b + 0u]]];
                const std::uint32_t g1 =
                    local_to_region[cd.meshlet_vertices[cn.vertex_offset + cd.local_indices[b + 1u]]];
                const std::uint32_t g2 =
                    local_to_region[cd.meshlet_vertices[cn.vertex_offset + cd.local_indices[b + 2u]]];
                if (g0 == g1 || g1 == g2 || g2 == g0) continue;
                dst.push_back(g0);
                dst.push_back(g1);
                dst.push_back(g2);
            }
        }
    }

    build_hierarchy_from_vertices(region_dag, tris_by_mat, opts);
    return region_dag;
}

DagCutResult select_cluster_dag_cut(const ClusterDag& dag, const DagCutView& view) {
    DagCutResult res{};
    if (dag.clusters.empty()) return res;
    res.min_lod_selected = 0xFFFFFFFFu;

    const double threshold = static_cast<double>(view.threshold_px);
    for (const auto& cn : dag.clusters) {
        const double self_px = projected_error_px(cn.self_cut_bounds, cn.self_error_m, view);
        const double parent_px = projected_error_px(cn.parent_cut_bounds, cn.parent_error_m, view);
        if (self_px <= threshold && parent_px > threshold) {
            if (view.enable_backface_cull && cn.bounds.cone_cutoff < 0.99f) {
                const double vx = static_cast<double>(cn.bounds.cone_apex[0]) - view.cam_x;
                const double vy = static_cast<double>(cn.bounds.cone_apex[1]) - view.cam_y;
                const double vz = static_cast<double>(cn.bounds.cone_apex[2]) - view.cam_z;
                const double vl = std::sqrt(vx * vx + vy * vy + vz * vz);
                if (vl > 1e-4) {
                    const double dp =
                        (vx * cn.bounds.cone_axis[0] + vy * cn.bounds.cone_axis[1] + vz * cn.bounds.cone_axis[2]) / vl;
                    if (dp >= static_cast<double>(cn.bounds.cone_cutoff)) {
                        ++res.backface_culled_count;
                        continue;
                    }
                }
            }
            res.visible_cluster_ids.push_back(cn.cluster_id);
            res.total_triangles += cn.triangle_count;
            res.min_lod_selected = std::min(res.min_lod_selected, cn.lod_level);
            res.max_lod_selected = std::max(res.max_lod_selected, cn.lod_level);
        }
    }
    if (res.visible_cluster_ids.empty()) {
        res.min_lod_selected = 0u;
    }
    return res;
}

DagCutVerification verify_cluster_dag_cut(const ClusterDag& dag, const DagCutResult& cut) {
    DagCutVerification ver{};
    if (dag.clusters.empty()) return ver;

    for (const auto& cn : dag.clusters) {
        if (cn.vertex_count > kClusterMaxVertices || cn.triangle_count > kClusterMaxTriangles) {
            ++ver.limit_violations;
        }
        for (const std::uint32_t pid : cn.parent_cluster_ids) {
            if (pid >= dag.clusters.size() || !(dag.clusters[pid].self_error_m > cn.self_error_m)) {
                ++ver.monotonicity_violations;
            }
        }
    }

    std::vector<std::uint32_t> covered(dag.clusters.size(), 0u);
    for (const std::uint32_t cid : cut.visible_cluster_ids) {
        if (cid >= dag.clusters.size()) {
            ++ver.limit_violations;
            continue;
        }
        ++covered[cid];
    }

    // Group groups by child lod_level and propagate coverage top-down from max_lod_level -> leaf LOD 0
    std::vector<std::vector<std::uint32_t>> groups_by_lod(dag.max_lod_level + 1u);
    for (const auto& g : dag.groups) {
        if (g.lod_level <= dag.max_lod_level) {
            groups_by_lod[g.lod_level].push_back(g.group_id);
        }
    }
    for (std::int32_t lod = static_cast<std::int32_t>(dag.max_lod_level) - 1; lod >= 0; --lod) {
        for (const std::uint32_t gid : groups_by_lod[static_cast<std::size_t>(lod)]) {
            const auto& g = dag.groups[gid];
            if (g.parent_cluster_ids.empty()) continue;
            std::uint32_t p_min = 0xFFFFFFFFu;
            std::uint32_t p_max = 0u;
            for (const std::uint32_t pid : g.parent_cluster_ids) {
                p_min = std::min(p_min, covered[pid]);
                p_max = std::max(p_max, covered[pid]);
            }
            if (p_min != p_max) {
                ++ver.overlapping_leaves;
            }
            if (p_min > 0u) {
                for (const std::uint32_t cid : g.child_cluster_ids) {
                    covered[cid] += p_min;
                }
            }
        }
    }

    for (const auto& cn : dag.clusters) {
        if (cn.lod_level != 0u) continue;
        if (covered[cn.cluster_id] == 0u) {
            ++ver.uncovered_leaves;
        } else if (covered[cn.cluster_id] > 1u) {
            ++ver.overlapping_leaves;
        }
    }

    ver.ok = (ver.uncovered_leaves == 0u && ver.overlapping_leaves == 0u && ver.monotonicity_violations == 0u &&
              ver.limit_violations == 0u);
    return ver;
}

Blake3Hash compute_cluster_dag_hash(const ClusterDag& dag) {
    std::vector<std::uint8_t> buf;
    buf.reserve(dag.vertices.size() * 16u + dag.clusters.size() * 64u + dag.local_indices.size());
    constexpr char kTag[] = "ISLWE/CLUSTER-DAG-V3";
    buf.insert(buf.end(), kTag, kTag + sizeof(kTag) - 1u);
    append_i64_le(buf, dag.origin_coord.x);
    append_i64_le(buf, dag.origin_coord.y);
    append_i64_le(buf, dag.origin_coord.z);
    append_u32_le(buf, static_cast<std::uint32_t>(dag.vertices.size()));
    append_u32_le(buf, static_cast<std::uint32_t>(dag.clusters.size()));
    append_u32_le(buf, static_cast<std::uint32_t>(dag.groups.size()));
    append_u32_le(buf, dag.max_lod_level);

    for (const auto& v : dag.vertices) {
        append_i32_le(buf, v.x_mm);
        append_i32_le(buf, v.y_mm);
        append_i32_le(buf, v.z_mm);
        append_u32_le(buf, v.mat_id);
        buf.push_back(v.ao_u8);
        buf.push_back(v.flags);
    }
    for (const std::uint32_t mv : dag.meshlet_vertices) {
        append_u32_le(buf, mv);
    }
    buf.insert(buf.end(), dag.local_indices.begin(), dag.local_indices.end());
    for (const auto& cn : dag.clusters) {
        append_u32_le(buf, cn.cluster_id);
        append_u32_le(buf, cn.lod_level);
        append_u32_le(buf, cn.group_id);
        append_u32_le(buf, cn.vertex_offset);
        append_u32_le(buf, cn.vertex_count);
        append_u32_le(buf, cn.index_offset);
        append_u32_le(buf, cn.triangle_count);
        append_u32_le(buf, cn.mat_id);
        append_i32_le(buf, static_cast<std::int32_t>(std::llround(static_cast<double>(cn.self_error_m) * 1000.0)));
        append_i32_le(buf, static_cast<std::int32_t>(std::llround(static_cast<double>(cn.bounds.center[0]) * 1000.0)));
        append_i32_le(buf, static_cast<std::int32_t>(std::llround(static_cast<double>(cn.bounds.center[1]) * 1000.0)));
        append_i32_le(buf, static_cast<std::int32_t>(std::llround(static_cast<double>(cn.bounds.center[2]) * 1000.0)));
        append_i32_le(buf, static_cast<std::int32_t>(std::llround(static_cast<double>(cn.bounds.radius) * 1000.0)));
    }
    return blake3_hash(buf);
}

} // namespace islwe::geometry
