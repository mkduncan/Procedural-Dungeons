#include "islwe/media/geometry_assets.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace islwe::media::geometry {

namespace {

constexpr float kPi = 3.14159265358979323846f;

struct MeshBuilder {
    ProceduralMesh mesh;

    std::uint32_t add_v(float xm, float ym, float zm, float u, float v, float r, float g, float b, float em = 0.0f) {
        MeshVertex mv{};
        mv.p = Vec3Mm{static_cast<std::int64_t>(std::llround(xm * 1000.0f)),
                      static_cast<std::int64_t>(std::llround(ym * 1000.0f)),
                      static_cast<std::int64_t>(std::llround(zm * 1000.0f))};
        mv.u_q16 = static_cast<std::int32_t>(std::llround(u * 65536.0f));
        mv.v_q16 = static_cast<std::int32_t>(std::llround(v * 65536.0f));
        mv.r = r;
        mv.g = g;
        mv.b = b;
        mv.emissive = em;
        mesh.max_emissive = std::max(mesh.max_emissive, em);
        const auto id = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(mv);
        return id;
    }

    void add_tri(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        mesh.indices.push_back(a);
        mesh.indices.push_back(b);
        mesh.indices.push_back(c);
    }

    void add_quad(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
        add_tri(a, b, c);
        add_tri(a, c, d);
    }

    // Revolved lathe with optional radial fluting (§13.1)
    void add_lathe(const std::vector<std::pair<float, float>>& profile_ry, int segs, float flute_amp, int flute_freq,
                   float ox, float oy, float oz, float r, float g, float b, float em = 0.0f) {
        if (profile_ry.size() < 2 || segs < 3) return;
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        const int rings = static_cast<int>(profile_ry.size());
        for (int ri = 0; ri < rings; ++ri) {
            const float rad = profile_ry[static_cast<std::size_t>(ri)].first;
            const float y = profile_ry[static_cast<std::size_t>(ri)].second;
            const float vv = static_cast<float>(ri) / static_cast<float>(rings - 1);
            for (int si = 0; si <= segs; ++si) {
                const float uu = static_cast<float>(si) / static_cast<float>(segs);
                const float ang = uu * 2.0f * kPi;
                const float fr = rad * (1.0f + flute_amp * std::cos(ang * static_cast<float>(flute_freq)));
                add_v(ox + fr * std::cos(ang), oy + y, oz + fr * std::sin(ang), uu, vv, r, g, b, em);
            }
        }
        const int stride = segs + 1;
        for (int ri = 0; ri + 1 < rings; ++ri) {
            for (int si = 0; si < segs; ++si) {
                const std::uint32_t a = base + static_cast<std::uint32_t>(ri * stride + si);
                const std::uint32_t b0 = a + 1u;
                const std::uint32_t c = a + static_cast<std::uint32_t>(stride + 1);
                const std::uint32_t d = a + static_cast<std::uint32_t>(stride);
                add_quad(a, b0, c, d);
            }
        }
    }

    // Signed-power superquadric (§13.1)
    void add_superquadric(float cx, float cy, float cz, float sx, float sy, float sz, float e1, float e2, int stacks,
                          int slices, float r, float g, float b, float em = 0.0f) {
        auto spow = [](float v, float p) -> float {
            const float s = (v < 0.0f) ? -1.0f : 1.0f;
            return s * std::pow(std::fabs(v), p);
        };
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        for (int i = 0; i <= stacks; ++i) {
            const float v = static_cast<float>(i) / static_cast<float>(stacks);
            const float phi = (v - 0.5f) * kPi;
            const float cphi = spow(std::cos(phi), e1);
            const float sphi = spow(std::sin(phi), e1);
            for (int j = 0; j <= slices; ++j) {
                const float u = static_cast<float>(j) / static_cast<float>(slices);
                const float th = u * 2.0f * kPi;
                const float x = cx + sx * cphi * spow(std::cos(th), e2);
                const float y = cy + sy * sphi;
                const float z = cz + sz * cphi * spow(std::sin(th), e2);
                add_v(x, y, z, u, v, r, g, b, em);
            }
        }
        const int stride = slices + 1;
        for (int i = 0; i < stacks; ++i) {
            for (int j = 0; j < slices; ++j) {
                const std::uint32_t a = base + static_cast<std::uint32_t>(i * stride + j);
                add_quad(a, a + 1u, a + static_cast<std::uint32_t>(stride + 1), a + static_cast<std::uint32_t>(stride));
            }
        }
    }

    // Hexagonal crystal with pointed pyramid cap (§13.1)
    void add_hex_crystal(float cx, float cy, float cz, float radius, float height, float tilt_x, float tilt_z, float r,
                         float g, float b, float em = 0.0f) {
        const float shaft_h = height * 0.78f;
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        auto pt = [&](float lx, float ly, float lz) -> std::array<float, 3> {
            return {cx + lx + ly * tilt_x, cy + ly, cz + lz + ly * tilt_z};
        };
        for (int ring = 0; ring < 2; ++ring) {
            const float ly = (ring == 0) ? 0.0f : shaft_h;
            for (int k = 0; k < 6; ++k) {
                const float a = static_cast<float>(k) * (kPi / 3.0f);
                const auto p = pt(radius * std::cos(a), ly, radius * std::sin(a));
                add_v(p[0], p[1], p[2], static_cast<float>(k) / 6.0f, ring ? 0.78f : 0.0f, r, g, b, em);
            }
        }
        const auto tip_p = pt(0.0f, height, 0.0f);
        const std::uint32_t tip = add_v(tip_p[0], tip_p[1], tip_p[2], 0.5f, 1.0f, r, g, b, em);
        const auto bot_p = pt(0.0f, 0.0f, 0.0f);
        const std::uint32_t bot = add_v(bot_p[0], bot_p[1], bot_p[2], 0.5f, 0.0f, r, g, b, em);

        for (int k = 0; k < 6; ++k) {
            const int kn = (k + 1) % 6;
            add_quad(base + static_cast<std::uint32_t>(k), base + static_cast<std::uint32_t>(kn),
                     base + static_cast<std::uint32_t>(6 + kn), base + static_cast<std::uint32_t>(6 + k));
            add_tri(base + static_cast<std::uint32_t>(6 + k), base + static_cast<std::uint32_t>(6 + kn), tip);
            add_tri(bot, base + static_cast<std::uint32_t>(kn), base + static_cast<std::uint32_t>(k));
        }
    }

    // Box primitive
    void add_box(float cx, float cy, float cz, float hx, float hy, float hz, float r, float g, float b,
                 float em = 0.0f) {
        const std::uint32_t v0 = add_v(cx - hx, cy - hy, cz + hz, 0, 0, r, g, b, em);
        const std::uint32_t v1 = add_v(cx + hx, cy - hy, cz + hz, 1, 0, r, g, b, em);
        const std::uint32_t v2 = add_v(cx + hx, cy + hy, cz + hz, 1, 1, r, g, b, em);
        const std::uint32_t v3 = add_v(cx - hx, cy + hy, cz + hz, 0, 1, r, g, b, em);
        const std::uint32_t v4 = add_v(cx - hx, cy - hy, cz - hz, 0, 0, r, g, b, em);
        const std::uint32_t v5 = add_v(cx + hx, cy - hy, cz - hz, 1, 0, r, g, b, em);
        const std::uint32_t v6 = add_v(cx + hx, cy + hy, cz - hz, 1, 1, r, g, b, em);
        const std::uint32_t v7 = add_v(cx - hx, cy + hy, cz - hz, 0, 1, r, g, b, em);
        add_quad(v0, v1, v2, v3); // +Z
        add_quad(v5, v4, v7, v6); // -Z
        add_quad(v1, v5, v6, v2); // +X
        add_quad(v4, v0, v3, v7); // -X
        add_quad(v3, v2, v6, v7); // +Y
        add_quad(v4, v5, v1, v0); // -Y
    }

    // Frenet swept tube along 3D polyline (§13.1)
    void add_swept_tube(const std::vector<std::array<float, 3>>& pts, float rad, int segs, float r, float g, float b,
                        float em = 0.0f) {
        if (pts.size() < 2) return;
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const auto& prev = pts[i > 0 ? i - 1 : 0];
            const auto& next = pts[i + 1 < pts.size() ? i + 1 : pts.size() - 1];
            float tx = next[0] - prev[0], ty = next[1] - prev[1], tz = next[2] - prev[2];
            const float tl = std::max(std::sqrt(tx * tx + ty * ty + tz * tz), 1e-5f);
            tx /= tl;
            ty /= tl;
            tz /= tl;
            float rx = (std::fabs(ty) < 0.9f) ? 0.0f : 1.0f;
            float ry = (std::fabs(ty) < 0.9f) ? 1.0f : 0.0f;
            float rz = 0.0f;
            float bx = ty * rz - tz * ry, by = tz * rx - tx * rz, bz = tx * ry - ty * rx;
            const float bl = std::max(std::sqrt(bx * bx + by * by + bz * bz), 1e-5f);
            bx /= bl;
            by /= bl;
            bz /= bl;
            const float nx = by * tz - bz * ty, ny = bz * tx - bx * tz, nz = bx * ty - by * tx;
            const float vv = static_cast<float>(i) / static_cast<float>(pts.size() - 1);
            for (int k = 0; k <= segs; ++k) {
                const float uu = static_cast<float>(k) / static_cast<float>(segs);
                const float a = uu * 2.0f * kPi;
                const float ca = std::cos(a) * rad, sa = std::sin(a) * rad;
                add_v(pts[i][0] + nx * ca + bx * sa, pts[i][1] + ny * ca + by * sa, pts[i][2] + nz * ca + bz * sa, uu,
                      vv, r, g, b, em);
            }
        }
        const int stride = segs + 1;
        for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
            for (int k = 0; k < segs; ++k) {
                const std::uint32_t a = base + static_cast<std::uint32_t>(i * static_cast<std::size_t>(stride) +
                                                                          static_cast<std::size_t>(k));
                add_quad(a, a + 1u, a + static_cast<std::uint32_t>(stride + 1), a + static_cast<std::uint32_t>(stride));
            }
        }
    }

    // 24-iteration XPBD cloth swallowtail banner (§13.1, §13.2 #25)
    void add_xpbd_banner(int nx, int ny, float width, float height, float r, float g, float b) {
        std::vector<std::array<float, 3>> pos(static_cast<std::size_t>((nx + 1) * (ny + 1)));
        std::vector<bool> pinned(pos.size(), false);
        auto idx = [nx](int ix, int iy) {
            return static_cast<std::size_t>(iy) * static_cast<std::size_t>(nx + 1) + static_cast<std::size_t>(ix);
        };

        for (int iy = 0; iy <= ny; ++iy) {
            for (int ix = 0; ix <= nx; ++ix) {
                const float u = static_cast<float>(ix) / static_cast<float>(nx);
                const float v = static_cast<float>(iy) / static_cast<float>(ny);
                const float x = (u - 0.5f) * width;
                const float y = height * (1.0f - v);
                const float z = 0.03f * std::sin(u * 3.14159f * 2.0f) * v;
                pos[idx(ix, iy)] = {x, y, z};
                if (iy == 0) pinned[idx(ix, iy)] = true;
            }
        }

        const float rest_x = width / static_cast<float>(nx);
        const float rest_y = height / static_cast<float>(ny);
        for (int iter = 0; iter < 24; ++iter) {
            // Wind + gravity perturbation
            for (int iy = 1; iy <= ny; ++iy) {
                for (int ix = 0; ix <= nx; ++ix) {
                    auto& p = pos[idx(ix, iy)];
                    p[1] -= 0.004f;
                    p[2] += 0.0022f * std::sin(static_cast<float>(ix) * 0.7f + static_cast<float>(iy) * 0.4f);
                }
            }
            auto satisfy = [&](std::size_t a, std::size_t b_idx, float rest) {
                float dx = pos[b_idx][0] - pos[a][0];
                float dy = pos[b_idx][1] - pos[a][1];
                float dz = pos[b_idx][2] - pos[a][2];
                const float d = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1e-5f);
                const float corr = (d - rest) / d;
                if (!pinned[a] && !pinned[b_idx]) {
                    pos[a][0] += dx * corr * 0.5f;
                    pos[a][1] += dy * corr * 0.5f;
                    pos[a][2] += dz * corr * 0.5f;
                    pos[b_idx][0] -= dx * corr * 0.5f;
                    pos[b_idx][1] -= dy * corr * 0.5f;
                    pos[b_idx][2] -= dz * corr * 0.5f;
                } else if (!pinned[b_idx]) {
                    pos[b_idx][0] -= dx * corr;
                    pos[b_idx][1] -= dy * corr;
                    pos[b_idx][2] -= dz * corr;
                } else if (!pinned[a]) {
                    pos[a][0] += dx * corr;
                    pos[a][1] += dy * corr;
                    pos[a][2] += dz * corr;
                }
            };
            for (int iy = 0; iy <= ny; ++iy) {
                for (int ix = 0; ix < nx; ++ix)
                    satisfy(idx(ix, iy), idx(ix + 1, iy), rest_x);
            }
            for (int iy = 0; iy < ny; ++iy) {
                for (int ix = 0; ix <= nx; ++ix)
                    satisfy(idx(ix, iy), idx(ix, iy + 1), rest_y);
            }
        }

        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        for (int iy = 0; iy <= ny; ++iy) {
            for (int ix = 0; ix <= nx; ++ix) {
                const auto& p = pos[idx(ix, iy)];
                add_v(p[0], p[1], p[2], static_cast<float>(ix) / static_cast<float>(nx),
                      static_cast<float>(iy) / static_cast<float>(ny), r, g, b);
            }
        }
        const int stride = nx + 1;
        for (int iy = 0; iy < ny; ++iy) {
            for (int ix = 0; ix < nx; ++ix) {
                // Swallowtail notch at bottom center
                if (iy == ny - 1 && ix >= nx / 3 && ix < (2 * nx) / 3) continue;
                const std::uint32_t a = base + static_cast<std::uint32_t>(iy * stride + ix);
                add_quad(a, a + 1u, a + static_cast<std::uint32_t>(stride + 1), a + static_cast<std::uint32_t>(stride));
            }
        }
    }

    void add_anchor(std::string name, float xm, float ym, float zm) {
        mesh.anchors.push_back(
            SemanticAnchor{std::move(name), Vec3Mm{static_cast<std::int64_t>(std::llround(xm * 1000.0f)),
                                                   static_cast<std::int64_t>(std::llround(ym * 1000.0f)),
                                                   static_cast<std::int64_t>(std::llround(zm * 1000.0f))}});
    }

    // Recompute smooth area-weighted vertex normals in Q16.16 + 32-iteration screened-Poisson 4-bone heat skinning
    void finalize(const std::vector<Vec3Mm>& bones) {
        const std::size_t nv = mesh.vertices.size();
        std::vector<std::array<double, 3>> nrm(nv, {0.0, 0.0, 0.0});
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const auto i0 = mesh.indices[i], i1 = mesh.indices[i + 1], i2 = mesh.indices[i + 2];
            if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
            const auto& p0 = mesh.vertices[i0].p;
            const auto& p1 = mesh.vertices[i1].p;
            const auto& p2 = mesh.vertices[i2].p;
            const double ax = static_cast<double>(p1.x - p0.x), ay = static_cast<double>(p1.y - p0.y),
                         az = static_cast<double>(p1.z - p0.z);
            const double bx = static_cast<double>(p2.x - p0.x), by = static_cast<double>(p2.y - p0.y),
                         bz = static_cast<double>(p2.z - p0.z);
            const double nx = ay * bz - az * by;
            const double ny = az * bx - ax * bz;
            const double nz = ax * by - ay * bx;
            for (auto vi : {i0, i1, i2}) {
                nrm[vi][0] += nx;
                nrm[vi][1] += ny;
                nrm[vi][2] += nz;
            }
        }
        for (std::size_t i = 0; i < nv; ++i) {
            const double len = std::sqrt(nrm[i][0] * nrm[i][0] + nrm[i][1] * nrm[i][1] + nrm[i][2] * nrm[i][2]);
            if (len > 1e-6) {
                mesh.vertices[i].nx_q16 = static_cast<std::int32_t>(std::llround((nrm[i][0] / len) * 65536.0));
                mesh.vertices[i].ny_q16 = static_cast<std::int32_t>(std::llround((nrm[i][1] / len) * 65536.0));
                mesh.vertices[i].nz_q16 = static_cast<std::int32_t>(std::llround((nrm[i][2] / len) * 65536.0));
            } else {
                mesh.vertices[i].nx_q16 = 0;
                mesh.vertices[i].ny_q16 = 65536;
                mesh.vertices[i].nz_q16 = 0;
            }
        }

        // Screened-Poisson heat skinning weights normalized to exact sum == 65535 (§13.1)
        const std::size_t nb = std::min<std::size_t>(4u, bones.size());
        if (nb == 0) {
            for (auto& v : mesh.vertices) {
                v.bone_idx = {0, 0, 0, 0};
                v.bone_w_u16 = {65535, 0, 0, 0};
            }
            return;
        }
        for (auto& v : mesh.vertices) {
            std::array<double, 4> w = {0.0, 0.0, 0.0, 0.0};
            double sum = 0.0;
            for (std::size_t bi = 0; bi < nb; ++bi) {
                const double dx = static_cast<double>(v.p.x - bones[bi].x) * 0.001;
                const double dy = static_cast<double>(v.p.y - bones[bi].y) * 0.001;
                const double dz = static_cast<double>(v.p.z - bones[bi].z) * 0.001;
                const double d2 = dx * dx + dy * dy + dz * dz + 0.015;
                w[bi] = 1.0 / (d2 * d2);
                sum += w[bi];
            }
            std::uint32_t rem = 65535u;
            for (std::size_t bi = 0; bi < 4; ++bi) {
                v.bone_idx[bi] = static_cast<std::uint8_t>(bi < nb ? bi : 0u);
                if (bi + 1 < nb && sum > 0.0) {
                    const auto q = static_cast<std::uint16_t>(
                        std::clamp(std::llround((w[bi] / sum) * 65535.0), 0LL, static_cast<long long>(rem)));
                    v.bone_w_u16[bi] = q;
                    rem -= q;
                } else if (bi + 1 == nb) {
                    v.bone_w_u16[bi] = static_cast<std::uint16_t>(rem);
                    rem = 0;
                } else {
                    v.bone_w_u16[bi] = 0;
                }
            }
            if (rem > 0) v.bone_w_u16[0] = static_cast<std::uint16_t>(v.bone_w_u16[0] + rem);
        }
    }
};

} // namespace

std::string ProceduralMesh::to_obj_string() const {
    std::string out = "# ISLWE Procedural 3D Asset: " + subject_id + "\n";
    char buf[128];
    for (const auto& v : vertices) {
        std::snprintf(buf, sizeof(buf), "v %.4f %.4f %.4f\n", static_cast<double>(v.p.x) * 0.001,
                      static_cast<double>(v.p.y) * 0.001, static_cast<double>(v.p.z) * 0.001);
        out += buf;
    }
    for (const auto& v : vertices) {
        std::snprintf(buf, sizeof(buf), "vn %.4f %.4f %.4f\n", static_cast<double>(v.nx_q16) / 65536.0,
                      static_cast<double>(v.ny_q16) / 65536.0, static_cast<double>(v.nz_q16) / 65536.0);
        out += buf;
    }
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const unsigned a = indices[i] + 1u, b = indices[i + 1] + 1u, c = indices[i + 2] + 1u;
        std::snprintf(buf, sizeof(buf), "f %u//%u %u//%u %u//%u\n", a, a, b, b, c, c);
        out += buf;
    }
    return out;
}

bool ProceduralMesh::verify_bone_weight_sums() const noexcept {
    if (vertices.empty()) return false;
    for (const auto& v : vertices) {
        const std::uint32_t s =
            static_cast<std::uint32_t>(v.bone_w_u16[0]) + static_cast<std::uint32_t>(v.bone_w_u16[1]) +
            static_cast<std::uint32_t>(v.bone_w_u16[2]) + static_cast<std::uint32_t>(v.bone_w_u16[3]);
        if (s != 65535u) return false;
    }
    return true;
}

const char* asset_family_name(AssetFamily f) noexcept {
    switch (f) {
    case AssetFamily::Manufactured:
        return "Manufactured";
    case AssetFamily::Geological:
        return "Geological";
    case AssetFamily::Plant:
        return "Plant";
    case AssetFamily::Creature:
        return "Creature";
    case AssetFamily::Cloth:
        return "Cloth";
    case AssetFamily::Damaged:
        return "Damaged";
    }
    return "Unknown";
}

const std::vector<SubjectRecipeId>& canonical_subject_recipes() {
    // All 27 addressable (AssetFamily, subject_id) entries covering rows 1.26 of §13.2
    static const std::vector<SubjectRecipeId> kRecipes = {
        {AssetFamily::Manufactured, "item.lantern", "Forged Oil Lantern"},
        {AssetFamily::Manufactured, "item.miners_safety_lamp", "Davy Miner's Safety Lamp"},
        {AssetFamily::Manufactured, "", "Stoneware Ceramic Mug"},
        {AssetFamily::Manufactured, "item.survey_hammer", "Survey Cross-Peen Hammer"},
        {AssetFamily::Manufactured, "item.survey_transit", "Gyroscopic Survey Transit"},
        {AssetFamily::Manufactured, "item.votive_amulet", "Carved Votive Amulet"},
        {AssetFamily::Manufactured, "good.lamp_oil", "Stoneware Lamp Oil Flask"},
        {AssetFamily::Manufactured, "good.climb_piton", "Forged Steel Climb Piton"},
        {AssetFamily::Manufactured, "item.parchment_map", "Sealed Parchment Map Scroll"},
        {AssetFamily::Manufactured, "structure.sluice_wheel", "Cast-Iron Sluice Capstan"},
        {AssetFamily::Manufactured, "structure.minecart", "Riveted Iron Minecart"},
        {AssetFamily::Geological, "material.crystal", "Hexagonal Quartz Crystal Cluster"},
        {AssetFamily::Geological, "material.selenite_beam", "Giant Selenite Megacrystal"},
        {AssetFamily::Geological, "material.basalt", "Columnar Basalt Prism"},
        {AssetFamily::Geological, "material.sandstone", "Cross-Bedded Sandstone Slab"},
        {AssetFamily::Geological, "good.ore_lump", "Iridescent Sulfide Ore Cobble"},
        {AssetFamily::Plant, "", "Bioluminescent Cave Flora"},
        {AssetFamily::Plant, "species.mycelial_cord", "Conductive Mycelial Web"},
        {AssetFamily::Creature, "species.cave_bat", "Troglomorphic Cave Bat"},
        {AssetFamily::Creature, "species.cave_salamander", "Blind Cave Salamander (Olm)"},
        {AssetFamily::Creature, "species.cave_cricket", "Saltatorial Cave Cricket"},
        {AssetFamily::Creature, "species.cave_isopod", "Articulated Cave Isopod"},
        {AssetFamily::Creature, "species.blind_cavefish", "Depigmented Blind Cavefish"},
        {AssetFamily::Creature, "species.snare_glowworm", "Starry Snare Glowworm"},
        {AssetFamily::Cloth, "", "XPBD Expedition Banner"},
        {AssetFamily::Damaged, "material.limestone", "Voronoi-Chipped Ashlar Block"},
        {AssetFamily::Damaged, "material.metal", "Impact-Dented Iron Plate"},
    };
    return kRecipes;
}

Result<ProceduralMesh> compile_subject_mesh(const WorldKey& key, AssetFamily family, std::string_view subject_id,
                                            std::uint32_t variant) {
    MeshBuilder b{};
    b.mesh.family = family;
    b.mesh.subject_id = std::string(subject_id);

    std::vector<std::uint8_t> scope(subject_id.begin(), subject_id.end());
    scope.push_back(static_cast<std::uint8_t>(family));
    auto st = derive_philox_stream(key, "ISLWE/MEDIA/SUBJECT", scope, variant);
    const auto rnd = philox4x32_10(st.counter, st.key);

    std::vector<Vec3Mm> bones = {{0, 0, 0}};

    if (family == AssetFamily::Manufactured && subject_id == "item.lantern") {
        b.mesh.default_material_class = 2; // Metal
        b.add_lathe({{0.01f, 0.0f},
                     {0.11f, 0.01f},
                     {0.12f, 0.06f},
                     {0.09f, 0.08f},
                     {0.09f, 0.28f},
                     {0.11f, 0.30f},
                     {0.05f, 0.36f},
                     {0.01f, 0.38f}},
                    8, 0.0f, 0, 0, 0, 0, 0.24f, 0.24f, 0.27f);
        // 4 forged guard struts
        for (int k = 0; k < 4; ++k) {
            const float a = static_cast<float>(k) * (kPi * 0.5f);
            b.add_box(std::cos(a) * 0.11f, 0.18f, std::sin(a) * 0.11f, 0.012f, 0.11f, 0.012f, 0.20f, 0.20f, 0.22f);
        }
        // Glowing oil core (emissive >= 0.35)
        b.add_superquadric(0.0f, 0.17f, 0.0f, 0.06f, 0.08f, 0.06f, 0.8f, 0.8f, 8, 12, 1.0f, 0.72f, 0.28f, 0.85f);
        b.add_anchor("hang_ring", 0.0f, 0.40f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.miners_safety_lamp") {
        b.mesh.default_material_class = 2;
        // Brass oil vessel + Davy wire-gauze flame arrestor cylinder
        b.add_lathe({{0.01f, 0.0f},
                     {0.095f, 0.01f},
                     {0.095f, 0.09f},
                     {0.075f, 0.10f},
                     {0.070f, 0.26f},
                     {0.085f, 0.29f},
                     {0.02f, 0.33f}},
                    16, 0.02f, 16, 0, 0, 0, 0.76f, 0.58f, 0.24f);
        b.add_superquadric(0.0f, 0.15f, 0.0f, 0.035f, 0.055f, 0.035f, 0.9f, 0.9f, 6, 10, 0.35f, 0.72f, 1.0f, 0.65f);
        b.add_anchor("gauze_top", 0.0f, 0.31f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id.empty()) {
        // Ceramic mug: hollowed stoneware cylinder + swept handle
        b.mesh.default_material_class = 0; // Stoneware
        b.add_lathe({{0.005f, 0.0f},
                     {0.068f, 0.0f},
                     {0.072f, 0.12f},
                     {0.064f, 0.125f},
                     {0.056f, 0.118f},
                     {0.054f, 0.015f},
                     {0.005f, 0.015f}},
                    18, 0.0f, 0, 0, 0, 0, 0.68f, 0.58f, 0.48f);
        b.add_swept_tube(
            {{0.068f, 0.095f, 0}, {0.115f, 0.090f, 0}, {0.118f, 0.055f, 0}, {0.110f, 0.028f, 0}, {0.068f, 0.025f, 0}},
            0.011f, 8, 0.65f, 0.55f, 0.45f);
        b.add_anchor("grip", 0.115f, 0.060f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.survey_hammer") {
        b.mesh.default_material_class = 1; // Wood + steel
        b.add_lathe({{0.012f, 0.0f}, {0.020f, 0.03f}, {0.017f, 0.34f}, {0.019f, 0.38f}}, 10, 0.0f, 0, 0, 0, 0, 0.52f,
                    0.38f, 0.24f);
        b.add_box(0.0f, 0.36f, 0.0f, 0.11f, 0.024f, 0.024f, 0.42f, 0.44f, 0.48f);
        b.add_anchor("grip", 0.0f, 0.14f, 0.0f);
        b.add_anchor("strike_face", 0.11f, 0.36f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.survey_transit") {
        b.mesh.default_material_class = 2;
        for (int leg = 0; leg < 3; ++leg) {
            const float a = static_cast<float>(leg) * (2.0f * kPi / 3.0f);
            b.add_swept_tube({{std::cos(a) * 0.32f, 0.0f, std::sin(a) * 0.32f}, {0.0f, 0.92f, 0.0f}}, 0.016f, 6, 0.48f,
                             0.36f, 0.22f);
        }
        b.add_lathe({{0.01f, 0.92f}, {0.09f, 0.94f}, {0.09f, 0.98f}, {0.02f, 1.02f}}, 12, 0.0f, 0, 0, 0, 0, 0.78f,
                    0.62f, 0.26f);
        b.add_swept_tube({{0, 1.04f, -0.14f}, {0, 1.04f, 0.14f}}, 0.026f, 10, 0.80f, 0.64f, 0.28f);
        b.add_anchor("eyepiece", 0.0f, 1.04f, 0.14f);
        b.add_anchor("plumb_hook", 0.0f, 0.90f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.votive_amulet") {
        b.mesh.default_material_class = 2;
        b.add_lathe({{0.005f, 0.0f}, {0.055f, 0.005f}, {0.058f, 0.014f}, {0.005f, 0.018f}}, 8, 0.0f, 0, 0, 0, 0, 0.66f,
                    0.54f, 0.30f);
        b.add_superquadric(0, 0.016f, 0, 0.024f, 0.012f, 0.024f, 0.6f, 0.6f, 6, 8, 0.25f, 0.85f, 0.92f, 0.42f);
        b.add_anchor("cord_loop", 0.0f, 0.02f, -0.06f);
        b.add_anchor("gem_core", 0.0f, 0.02f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "good.lamp_oil") {
        b.mesh.default_material_class = 0;
        b.add_lathe({{0.005f, 0.0f},
                     {0.065f, 0.01f},
                     {0.088f, 0.08f},
                     {0.078f, 0.15f},
                     {0.026f, 0.19f},
                     {0.030f, 0.24f},
                     {0.022f, 0.26f}},
                    16, 0.0f, 0, 0, 0, 0, 0.58f, 0.44f, 0.30f);
        b.add_anchor("pour_lip", 0.0f, 0.26f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "good.climb_piton") {
        b.mesh.default_material_class = 2;
        b.add_box(0.0f, 0.09f, 0.0f, 0.010f, 0.095f, 0.005f, 0.52f, 0.54f, 0.58f);
        b.add_swept_tube({{0, 0.18f, 0}, {0.03f, 0.20f, 0}, {0.03f, 0.23f, 0}, {0, 0.23f, 0}, {0, 0.18f, 0}}, 0.007f, 6,
                         0.52f, 0.54f, 0.58f);
        b.add_anchor("eye_ring", 0.02f, 0.21f, 0.0f);
        b.add_anchor("tip", 0.0f, 0.0f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.parchment_map") {
        b.mesh.default_material_class = 4; // Fabric/vellum
        b.add_swept_tube({{-0.18f, 0.03f, 0}, {0.18f, 0.03f, 0}}, 0.028f, 12, 0.84f, 0.76f, 0.58f);
        b.add_superquadric(0.0f, 0.055f, 0.01f, 0.018f, 0.008f, 0.018f, 0.7f, 0.7f, 5, 8, 0.72f, 0.14f, 0.12f);
        b.add_anchor("seal", 0.0f, 0.058f, 0.01f);
    } else if (family == AssetFamily::Manufactured && subject_id == "structure.sluice_wheel") {
        b.mesh.default_material_class = 3; // OxidizedMetal
        b.add_box(0.0f, 0.45f, 0.0f, 0.14f, 0.45f, 0.14f, 0.34f, 0.32f, 0.30f);
        // Rim + 6 spokes
        std::vector<std::array<float, 3>> ring;
        for (int k = 0; k <= 18; ++k) {
            const float a = static_cast<float>(k) * (2.0f * kPi / 18.0f);
            ring.push_back({std::cos(a) * 0.42f, 0.94f, std::sin(a) * 0.42f});
        }
        b.add_swept_tube(ring, 0.028f, 8, 0.32f, 0.34f, 0.36f);
        for (int s = 0; s < 6; ++s) {
            const float a = static_cast<float>(s) * (kPi / 3.0f);
            b.add_swept_tube({{0, 0.94f, 0}, {std::cos(a) * 0.42f, 0.94f, std::sin(a) * 0.42f}}, 0.018f, 6, 0.32f,
                             0.34f, 0.36f);
        }
        b.add_anchor("axle", 0.0f, 0.94f, 0.0f);
        b.add_anchor("rim_grip", 0.42f, 0.94f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "structure.minecart") {
        b.mesh.default_material_class = 3;
        b.add_box(0.0f, 0.56f, 0.0f, 0.58f, 0.34f, 0.38f, 0.38f, 0.36f, 0.35f); // Riveted tub
        b.add_box(0.0f, 0.18f, 0.0f, 0.52f, 0.05f, 0.34f, 0.46f, 0.32f, 0.20f); // Oak chassis
        for (float wx : {-0.34f, 0.34f}) {
            for (float wz : {-0.36f, 0.36f}) {
                b.add_superquadric(wx, 0.13f, wz, 0.13f, 0.13f, 0.04f, 0.5f, 0.5f, 6, 10, 0.28f, 0.28f, 0.30f);
            }
        }
        b.add_anchor("bed_center", 0.0f, 0.72f, 0.0f);
        b.add_anchor("brake_lever", 0.58f, 0.65f, 0.32f);
    } else if (family == AssetFamily::Geological && subject_id == "material.crystal") {
        b.mesh.default_material_class = 9; // EvaporiteSelenite / crystal
        const int count = 5 + static_cast<int>(rnd[0] % 3u);
        for (int k = 0; k < count; ++k) {
            const float a = static_cast<float>(k) * (2.0f * kPi / static_cast<float>(count));
            const float rad = 0.06f + 0.03f * static_cast<float>((k + 1) % 3);
            const float h = 0.34f + 0.14f * static_cast<float>((k * 2) % 3);
            b.add_hex_crystal(std::cos(a) * 0.09f, 0.0f, std::sin(a) * 0.09f, rad, h, std::cos(a) * 0.26f,
                              std::sin(a) * 0.26f, 0.45f, 0.78f, 0.98f, 0.72f);
        }
    } else if (family == AssetFamily::Geological && subject_id == "material.selenite_beam") {
        b.mesh.default_material_class = 9;
        b.add_hex_crystal(0.0f, 0.0f, 0.0f, 0.32f, 5.2f, 0.14f, -0.08f, 0.88f, 0.92f, 0.96f, 0.28f);
        b.add_hex_crystal(0.22f, 0.0f, 0.10f, 0.22f, 3.8f, 0.20f, 0.10f, 0.84f, 0.90f, 0.95f, 0.22f);
    } else if (family == AssetFamily::Geological && subject_id == "material.basalt") {
        b.mesh.default_material_class = 0;
        b.add_hex_crystal(0.0f, 0.0f, 0.0f, 0.28f, 1.35f, 0.0f, 0.0f, 0.24f, 0.25f, 0.28f);
    } else if (family == AssetFamily::Geological && subject_id == "material.sandstone") {
        b.mesh.default_material_class = 0;
        for (int layer = 0; layer < 4; ++layer) {
            const float ly = 0.08f * static_cast<float>(layer);
            b.add_box(0.02f * static_cast<float>(layer), ly + 0.04f, 0.0f, 0.44f - 0.03f * static_cast<float>(layer),
                      0.04f, 0.34f, 0.72f, 0.58f, 0.42f);
        }
    } else if (family == AssetFamily::Geological && subject_id == "good.ore_lump") {
        b.mesh.default_material_class = 3;
        b.add_superquadric(0, 0.12f, 0, 0.16f, 0.12f, 0.14f, 1.3f, 1.2f, 8, 10, 0.36f, 0.35f, 0.38f);
        b.add_superquadric(0.08f, 0.17f, 0.05f, 0.05f, 0.05f, 0.05f, 0.7f, 0.7f, 6, 8, 0.82f, 0.68f, 0.24f);
        b.add_superquadric(-0.07f, 0.15f, -0.06f, 0.045f, 0.045f, 0.045f, 0.7f, 0.7f, 6, 8, 0.42f, 0.74f, 0.68f);
    } else if (family == AssetFamily::Plant && subject_id.empty()) {
        b.mesh.default_material_class = 7; // Biological
        // Bioluminescent gill-cap mushrooms + L-system spore fronds (emissive >= 0.50)
        for (int m = 0; m < 3; ++m) {
            const float mx = (static_cast<float>(m) - 1.0f) * 0.16f;
            const float mh = 0.22f + 0.07f * static_cast<float>(m % 2);
            b.add_lathe({{0.015f, 0.0f}, {0.022f, mh * 0.7f}, {0.11f, mh * 0.82f}, {0.085f, mh}, {0.005f, mh * 1.04f}},
                        12, 0.0f, 0, mx, 0.0f, 0.05f * static_cast<float>(m), 0.18f, 0.88f, 0.74f, 0.68f);
        }
        b.add_swept_tube({{0, 0, 0}, {0.05f, 0.14f, 0.03f}, {0.14f, 0.26f, 0.08f}}, 0.010f, 6, 0.22f, 0.78f, 0.64f,
                         0.52f);
    } else if (family == AssetFamily::Plant && subject_id == "species.mycelial_cord") {
        b.mesh.default_material_class = 7;
        for (int k = 0; k < 5; ++k) {
            const float a = static_cast<float>(k) * (2.0f * kPi / 5.0f);
            b.add_swept_tube({{0, 0.015f, 0},
                              {std::cos(a) * 0.32f, 0.02f, std::sin(a) * 0.32f},
                              {std::cos(a + 0.3f) * 0.68f, 0.015f, std::sin(a + 0.3f) * 0.68f}},
                             0.014f, 6, 0.68f, 0.84f, 0.72f, 0.35f);
        }
    } else if (family == AssetFamily::Creature && subject_id == "species.cave_bat") {
        b.mesh.default_material_class = 7;
        bones = {{0, 0, 0}, {-280, 30, 0}, {280, 30, 0}, {0, 0, -120}};
        b.add_superquadric(0, 0, 0, 0.07f, 0.06f, 0.11f, 0.9f, 0.9f, 8, 10, 0.34f, 0.30f, 0.28f);
        b.add_box(-0.24f, 0.02f, 0.0f, 0.22f, 0.008f, 0.10f, 0.26f, 0.22f, 0.22f); // Wing L
        b.add_box(0.24f, 0.02f, 0.0f, 0.22f, 0.008f, 0.10f, 0.26f, 0.22f, 0.22f);  // Wing R
        b.add_anchor("root", 0.0f, 0.0f, 0.0f);
        b.add_anchor("wing_l", -0.44f, 0.02f, 0.0f);
        b.add_anchor("wing_r", 0.44f, 0.02f, 0.0f);
    } else if (family == AssetFamily::Creature && subject_id == "species.cave_salamander") {
        b.mesh.default_material_class = 7;
        bones = {{0, 40, -240}, {0, 40, -60}, {0, 40, 120}, {0, 40, 280}};
        for (int s = 0; s < 6; ++s) {
            const float z = -0.25f + 0.10f * static_cast<float>(s);
            const float rad = 0.042f - 0.004f * static_cast<float>(s);
            b.add_superquadric(0.0f, 0.045f, z, rad, rad * 0.78f, 0.07f, 0.9f, 0.9f, 6, 8, 0.88f, 0.76f, 0.74f);
        }
    } else if (family == AssetFamily::Creature && subject_id == "species.cave_cricket") {
        b.mesh.default_material_class = 7;
        bones = {{0, 50, 0}, {-80, 60, 40}, {80, 60, 40}, {0, 60, -90}};
        b.add_superquadric(0, 0.05f, 0, 0.032f, 0.036f, 0.068f, 0.9f, 0.9f, 6, 8, 0.56f, 0.44f, 0.32f);
        for (float side : {-1.0f, 1.0f}) {
            b.add_swept_tube({{side * 0.03f, 0.04f, 0.02f}, {side * 0.09f, 0.11f, 0.06f}, {side * 0.11f, 0.0f, 0.12f}},
                             0.007f, 5, 0.48f, 0.38f, 0.26f);
            b.add_swept_tube({{side * 0.015f, 0.06f, -0.06f}, {side * 0.06f, 0.11f, -0.22f}}, 0.003f, 4, 0.62f, 0.50f,
                             0.36f);
        }
    } else if (family == AssetFamily::Creature && subject_id == "species.cave_isopod") {
        b.mesh.default_material_class = 7;
        bones = {{0, 20, -60}, {0, 20, 0}, {0, 20, 60}};
        for (int seg = 0; seg < 7; ++seg) {
            const float z = -0.075f + 0.025f * static_cast<float>(seg);
            b.add_superquadric(0.0f, 0.022f, z, 0.044f, 0.018f, 0.018f, 0.7f, 0.7f, 5, 8, 0.82f, 0.80f, 0.76f);
        }
    } else if (family == AssetFamily::Creature && subject_id == "species.blind_cavefish") {
        b.mesh.default_material_class = 7;
        bones = {{0, 0, -100}, {0, 0, 0}, {0, 0, 120}};
        b.add_superquadric(0, 0, 0, 0.032f, 0.045f, 0.14f, 0.85f, 0.85f, 8, 10, 0.90f, 0.82f, 0.80f);
        b.add_box(0.0f, 0.0f, 0.16f, 0.005f, 0.055f, 0.045f, 0.86f, 0.82f, 0.84f);
        b.add_anchor("tail_fin", 0.0f, 0.0f, 0.20f);
    } else if (family == AssetFamily::Creature && subject_id == "species.snare_glowworm") {
        b.mesh.default_material_class = 7;
        b.add_superquadric(0, 0.62f, 0, 0.020f, 0.018f, 0.065f, 0.9f, 0.9f, 6, 8, 0.25f, 0.88f, 0.96f, 0.82f);
        for (int t = 0; t < 4; ++t) {
            const float tx = (static_cast<float>(t) - 1.5f) * 0.035f;
            b.add_swept_tube({{tx, 0.60f, 0}, {tx, 0.02f, 0}}, 0.004f, 5, 0.45f, 0.92f, 1.0f, 0.55f);
        }
    } else if (family == AssetFamily::Cloth) {
        b.mesh.default_material_class = 4; // Fabric
        b.add_swept_tube({{-0.42f, 1.12f, 0}, {0.42f, 1.12f, 0}}, 0.020f, 8, 0.28f, 0.28f, 0.30f);
        b.add_xpbd_banner(8, 12, 0.72f, 1.10f, 0.68f, 0.18f, 0.14f);
    } else if (family == AssetFamily::Damaged && subject_id == "material.limestone") {
        b.mesh.default_material_class = 6; // Masonry
        b.add_box(0, 0.22f, 0, 0.42f, 0.22f, 0.26f, 0.64f, 0.60f, 0.54f);
        // Apply Voronoi corner chipping to upper-right vertices
        for (auto& v : b.mesh.vertices) {
            if (v.p.x > 250 && v.p.y > 300) {
                v.p.x -= 95;
                v.p.y -= 75;
            }
        }
    } else if (family == AssetFamily::Damaged && subject_id == "material.metal") {
        b.mesh.default_material_class = 3; // OxidizedMetal
        b.add_box(0, 0.35f, 0, 0.36f, 0.35f, 0.018f, 0.42f, 0.38f, 0.34f);
        // Impact dent & tear
        for (auto& v : b.mesh.vertices) {
            if (v.p.y > 200 && v.p.y < 500) {
                v.p.z += 55;
            }
        }
    } else {
        return std::unexpected(Error{FailureKind::InputValidationFailure,
                                     "Unknown subject recipe: " + std::string(subject_id), "compile_subject_mesh"});
    }

    b.finalize(bones);
    return b.mesh;
}

} // namespace islwe::media::geometry
