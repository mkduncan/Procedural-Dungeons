#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/core/spatial.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace islwe::tests {

// 5.25 What shines in a picture is what the world says that shines there: the walk, the census and the creatures ask
// the same list as the picture. And where a light is, something bright is drawn: a flame, a lantern, a mushroom.
// Nothing else is bright by itself. One room of each kind near the start is looked at, with the lamp out and a flare
// thrown.
void lights_have_a_thing() {
    std::set<runtime::ChunkArchetype> seen;
    std::size_t lights = 0u, pictures = 0u, without_a_thing = 0u, bright = 0u, without_a_light = 0u;
    for (const std::uint64_t seed : {42ull, 777ull}) {
        runtime::InfiniteWorldStreamer st(seed128_from_u64(seed, 0ull), 0u);
        for (std::int64_t i = 0; i < 125; ++i) {
            const ChunkCoord3D c{i % 5 - 2, i / 25 - 2, i / 5 % 5 - 2};
            if (!seen.insert(st.ensure_plan(c.x, c.y, c.z)->archetype).second) continue;
            float x = 16.384f, y = 12.0f, z = 16.384f;
            st.teleport_to_chunk(c.x, c.y, c.z, x, y, z, true);
            st.throw_flare_or_stone(x, y, z, 0.3f, 0.2f, -1.0f);
            std::vector<render::GpuPresentationVertex> vertices;
            std::vector<std::uint32_t> indices;
            render::SceneLightsUbo picture{};
            st.build_render_scene(1.0f, x, y, z, 0.0f, 0.0f, 0.0f, 0.0f, vertices, indices, picture);
            const auto origin = st.origin_chunk();
            const auto sources = st.light_sources();
            ++pictures;
            std::vector<render::GpuPresentationVertex> shining;
            for (const auto& v : vertices)
                if (std::max({v.r, v.g, v.b}) > 1.05f && std::hypot(v.x - x, v.y - y, v.z - z) < 90.0f)
                    shining.push_back(v);
            const auto apart = [](const auto& v, const auto& p) {
                return std::hypot(v.x - p[0], v.y - p[1], v.z - p[2]);
            };
            for (std::size_t k = 0; k < static_cast<std::size_t>(picture.meta[0]); ++k) {
                const auto& p = picture.pos_rad[k];
                const auto mm = [](std::int64_t chunk, float m) {
                    return chunk * runtime::kChunkExtentMm + std::llround(static_cast<double>(m) * 1000.0);
                };
                const Vec3Mm at{mm(origin.x, p[0]), mm(origin.y, p[1]), mm(origin.z, p[2])};
                ++lights;
                CHECK_MSG(std::ranges::any_of(sources,
                                              [&](const auto& s) {
                                                  return std::llabs(s.at_mm.x - at.x) < 50 &&
                                                         std::llabs(s.at_mm.y - at.y) < 50 &&
                                                         std::llabs(s.at_mm.z - at.z) < 50;
                                              }),
                          "a light of the picture at " + std::to_string(p[0]) + " " + std::to_string(p[1]) + " " +
                              std::to_string(p[2]) + " that is none of the world");
                if (std::ranges::any_of(shining, [&](const auto& v) { return apart(v, p) < 1.5f; })) continue;
                ++without_a_thing;
                CHECK_MSG(false, "nothing bright at the light " + std::to_string(p[0]) + " " + std::to_string(p[1]) +
                                     " " + std::to_string(p[2]) + " of " + std::to_string(picture.col_int[k][3]) +
                                     " cd in the room of kind " +
                                     std::to_string(static_cast<int>(st.ensure_plan(c.x, c.y, c.z)->archetype)));
            }
            bright += shining.size();
            float worst = 0.0f;
            std::size_t dark = 0u;
            render::GpuPresentationVertex example{};
            for (const auto& v : shining) {
                float nearest = 1.0e9f;
                for (std::size_t k = 0; k < static_cast<std::size_t>(picture.meta[0]); ++k)
                    nearest = std::min(nearest, apart(v, picture.pos_rad[k]));
                if (nearest < 2.5f) continue;
                ++dark;
                if (nearest > worst) worst = nearest, example = v;
            }
            without_a_light += dark;
            CHECK_MSG(dark == 0u, std::to_string(dark) + " bright corners without a light, for example " +
                                      std::to_string(example.x) + " " + std::to_string(example.y) + " " +
                                      std::to_string(example.z) + " colour " + std::to_string(example.r) + " " +
                                      std::to_string(example.g) + " " + std::to_string(example.b) +
                                      " in the room of kind " +
                                      std::to_string(static_cast<int>(st.ensure_plan(c.x, c.y, c.z)->archetype)));
        }
    }
    std::cout << "[5.25] " << lights << " lights in " << pictures << " pictures\n";
    CHECK(pictures >= 5u && lights >= 3u * pictures);
}

} // namespace islwe::tests
