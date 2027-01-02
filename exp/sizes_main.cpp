// How large the ready-made things of the caves are, slice by slice
#include "infinite_world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wfloat-conversion"

using namespace islwe;
using namespace islwe::runtime;

int main() {
    for (const std::uint64_t seed : {42ull, 777ull, 2026ull, 1ull, 2ull, 3ull, 4ull, 5ull}) {
        InfiniteWorldStreamer s(seed128_from_u64(0x1517E2026ull, seed), 1u, 0u, 64u);
        s.init_subject_templates();
        for (std::size_t t = 0; t < 24u; ++t) {
            const auto& tpl = s.subject_templates_[t];
            if (tpl.verts.empty()) continue;
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (const auto& v : tpl.verts) {
                const float p[3] = {v.x, v.y, v.z};
                for (int i = 0; i < 3; ++i) lo[i] = std::min(lo[i], p[i]), hi[i] = std::max(hi[i], p[i]);
            }
            std::printf("seed %llu template %zu: %zu vertices, x %.3f to %.3f, y %.3f to %.3f, z %.3f to %.3f\n",
                        static_cast<unsigned long long>(seed), t, tpl.verts.size(), lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
            if (t < 11u || t > 14u) continue;
            for (int k = 0; k < 8; ++k) {
                const float a = lo[1] + (hi[1] - lo[1]) * k / 8.0f, b = lo[1] + (hi[1] - lo[1]) * (k + 1) / 8.0f;
                float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f, r = 0.0f;
                for (std::size_t i = 0; i + 2 < tpl.indices.size(); i += 3)
                    for (int e = 0; e < 3; ++e) {
                        const auto& p = tpl.verts[tpl.indices[i + e]];
                        const auto& q = tpl.verts[tpl.indices[i + (e + 1) % 3]];
                        for (int n = 0; n <= 16; ++n) {
                            const float u = n / 16.0f, y = p.y + (q.y - p.y) * u;
                            if (y < a || y > b) continue;
                            const float x = p.x + (q.x - p.x) * u, z = p.z + (q.z - p.z) * u;
                            x0 = std::min(x0, x), x1 = std::max(x1, x), z0 = std::min(z0, z), z1 = std::max(z1, z);
                            r = std::max(r, std::hypot(x, z));
                        }
                    }
                std::printf("   y %.2f to %.2f: x %.3f to %.3f, z %.3f to %.3f, farthest %.3f\n", a, b, x0, x1, z0, z1, r);
            }
        }
    }
    return 0;
}
