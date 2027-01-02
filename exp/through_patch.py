"""Applies body.diff and lets the tests say what stands at some places (THROUGH=<file>: seed x y z in millimetres)"""
import os, pathlib, subprocess
subprocess.run(["git", "apply", "--exclude=.github/*", os.environ["RUNNER_TEMP"] + "/exp/body.diff"], check=True)
p = pathlib.Path("tests/islwe_tests/drawn_is_solid.cpp")
t = p.read_text(encoding="utf-8")
a = "void drawn_is_solid(std::uint64_t first_seed"
assert t.count(a) == 1
t = t.replace(a, r'''void what_stands_at(const char* list) {
    std::ifstream in(list);
    std::uint64_t seed = 0;
    std::int64_t x = 0, y = 0, z = 0;
    while (in >> seed >> x >> y >> z) {
        runtime::WorldSource source(seed128_from_u64(0x1517E2026ull, seed));
        InfiniteWorldStreamer st(source, 1u, 0u, 400u);
        const ChunkCoord3D c{floor_div(x, kChunkExtentMm), floor_div(y, kChunkExtentMm), floor_div(z, kChunkExtentMm)};
        const auto plan = st.ensure_plan(c.x, c.y, c.z);
        const Point at_m{static_cast<float>(x - c.x * kChunkExtentMm) * 0.001f,
                         static_cast<float>(y - c.y * kChunkExtentMm) * 0.001f,
                         static_cast<float>(z - c.z * kChunkExtentMm) * 0.001f};
        std::cout << "PLACE " << seed << " " << x << " " << y << " " << z << " room " << c.x << "," << c.y << "," << c.z
                  << " archetype " << static_cast<int>(plan->archetype) << " local " << at(at_m) << "\n";
        const std::size_t rock = st.extract_chunk_raw_surface(c, 0u).vertices.size();
        const auto mesh = st.build_chunk_mesh(c.x, c.y, c.z, 0u);
        for (const DrawnPart& part : parts_of(mesh.vertices, mesh.indices, rock)) {
            bool near = true;
            for (std::size_t k = 0; k < 3u; ++k)
                near = near && at_m[k] > part.low[k] - 0.3f && at_m[k] < part.high[k] + 0.3f;
            if (!near) continue;
            float d = 1e9f;
            for (const auto& tri : part.triangles)
                d = std::min(d, distance_to_triangle(tri, at_m));
            std::cout << "  part of " << part.triangles.size() << " triangles, material " << part.material << ", "
                      << at(part.low) << " to " << at(part.high) << ", size " << part.high[0] - part.low[0] << " "
                      << part.high[1] - part.low[1] << " " << part.high[2] - part.low[2] << ", " << d << " m off\n";
        }
        InfiniteWorldStreamer::CollisionSurroundings around{};
        for (const float aside : {-0.4f, -0.2f, 0.0f, 0.2f, 0.4f})
            std::cout << "  solid at " << aside << ": x "
                      << st.eval_collision_sdf_mm(Vec3Mm{x + mm(aside), y, z}) << " z "
                      << st.eval_collision_sdf_mm(Vec3Mm{x, y, z + mm(aside)}) << "\n";
        for (const auto& l : plan->laid_things)
            if (std::hypot(l.lx - at_m[0], l.lz - at_m[2]) < 1.5f)
                std::cout << "  laid " << l.tpl << " at " << at({l.lx, l.ly, l.lz}) << "\n";
        for (const auto& e : st.snapshot_entities())
            if (std::hypot(static_cast<double>(e.pos_mm.x - x), static_cast<double>(e.pos_mm.z - z)) < 1'500.0 &&
                std::abs(e.pos_mm.y - y) < 2'500)
                std::cout << "  thing " << static_cast<int>(e.kind) << "/" << static_cast<int>(e.subtype) << " at " << e.pos_mm.x
                          << " " << e.pos_mm.y << " " << e.pos_mm.z << "\n";
    }
}

''' + a)
t = t.replace('#include <iostream>\n', '#include <fstream>\n#include <iostream>\n')
p.write_text(t, encoding="utf-8")
p = pathlib.Path("tests/islwe_tests/main.cpp")
t = p.read_text(encoding="utf-8")
a = "    if (stress_async_loops > 0) {\n"
assert t.count(a) == 1
t = t.replace(a, '    if (const char* list = std::getenv("THROUGH")) {\n        what_stands_at(list);\n        return 0;\n    }\n' + a)
i = t.index("void") if "namespace islwe::tests {" not in t else None
p.write_text(t, encoding="utf-8")
p = pathlib.Path("tests/islwe_tests/test_harness.hpp")
t = p.read_text(encoding="utf-8")
a = "void drawn_is_solid("
assert t.count(a) == 1
p.write_text(t.replace(a, "void what_stands_at(const char* list);\n" + a), encoding="utf-8")
