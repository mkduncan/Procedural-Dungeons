#if defined(__clang__)
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wfloat-conversion"
#pragma GCC diagnostic ignored "-Wuseless-cast"
#elif defined(_MSC_VER)
#pragma warning(disable : 4244 4267 4365 4018 4389 4456 4457 4458 4459 4242 4245 4305)
#endif
// Experiment, never merged: tiles of real chunks. walk-probe <first seed> <last seed> <threads> <pairs>
#include "infinite_world.hpp"
#include "islwe/core/crypto.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <queue>
#include <thread>
#include <vector>

using namespace islwe;
using namespace islwe::navigation;

namespace {
double ms_since(std::chrono::steady_clock::time_point a) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
}
struct Key {
    int chunk, x, z, i;
    auto operator<=>(const Key&) const = default;
};
} // namespace

int run_walk_probe(int first, int last, int threads, int pairs_each) {
    ScopedDeterministicFp fp;
    double snap_ms = 0, build_ms = 0, most_ms = 0, way_us = 0;
    long tiles = 0, ways = 0, pairs = 0, both = 0, flood_only = 0, way_only = 0, hubs = 0, hub_ways = 0, hub_floods = 0, no_hub = 0,
         beyond = 0;
    unsigned most_nodes = 0;
    int most_layers = 0;
    for (int seed = first; seed <= last; ++seed) {
        runtime::InfiniteWorldStreamer world(seed128_from_u64(0ull, static_cast<std::uint64_t>(seed)), 0u);
        std::vector<ChunkCoord3D> chunks;
        for (int y = -1; y <= 0; ++y)
            for (int z = 0; z < 2; ++z)
                for (int x = 0; x < 2; ++x)
                    chunks.push_back(ChunkCoord3D{x, y, z});
        std::vector<runtime::WalkGroundSnapshot> ground;
        for (const auto& c : chunks) {
            const auto a = std::chrono::steady_clock::now();
            (void)world.ensure_plan(c.x, c.y, c.z);
            ground.push_back(world.walk_ground_of(c));
            snap_ms += ms_since(a);
        }
        std::vector<std::shared_ptr<const WalkTile>> built(chunks.size());
        std::vector<WalkFloors> floors(chunks.size());
        std::vector<double> took(chunks.size());
        std::atomic<std::size_t> next{0};
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back([&] {
                for (std::size_t i = next++; i < chunks.size(); i = next++) {
                    const auto a = std::chrono::steady_clock::now();
                    built[i] = world.build_walk_tile(ground[i], &floors[i]);
                    took[i] = ms_since(a);
                }
            });
        for (auto& t : pool)
            t.join();
        std::vector<std::uint8_t> hashes;
        WalkMesh mesh;
        std::size_t polygons = 0;
        for (std::size_t i = 0; i < chunks.size(); ++i) {
            const auto& t = *built[i];
            const auto h = t.hash();
            hashes.insert(hashes.end(), h.begin(), h.end());
            build_ms += took[i];
            most_ms = std::max(most_ms, took[i]);
            ++tiles;
            beyond += t.regions_beyond_layers;
            most_layers = std::max<int>(most_layers, t.layers);
            polygons += t.polygons.size();
            mesh.set_tile(built[i]);
            long cells[5] = {};
            for (const auto& column : floors[i])
                for (const auto& f : column)
                    ++cells[static_cast<int>(f.area)];
            std::fprintf(stderr, "TILE %d (%d %d %d): %.0f ms, %zu polygons, %d layers, %zu heights, cells %ld %ld %ld %ld\n", seed,
                         (int)chunks[i].x, (int)chunks[i].y, (int)chunks[i].z, took[i], t.polygons.size(), t.layers, t.heights.size(),
                         cells[1], cells[2], cells[3], cells[4]);
        }
        const auto all = blake3_hash(hashes);
        std::printf("SEED %d polygons %zu hash %s\n", seed, polygons, hex_encode(all).c_str());

        // Flood over the same floors, across the sides of the chunks
        const auto index_of = [&](int x, int y, int z) { return (y + 1) * 4 + z * 2 + x; };
        std::map<Key, int> area;
        std::vector<Key> keys;
        int areas = 0;
        for (int c = 0; c < (int)chunks.size(); ++c)
            for (int z = 0; z < 128; ++z)
                for (int x = 0; x < 128; ++x)
                    for (int i = 0; i < (int)floors[c][z * 128 + x].size(); ++i) {
                        if (floors[c][z * 128 + x][i].area == WalkArea::None || area.count({c, x, z, i})) continue;
                        std::queue<Key> q;
                        std::vector<Key> found;
                        q.push({c, x, z, i});
                        area[{c, x, z, i}] = areas;
                        while (!q.empty()) {
                            const Key k = q.front();
                            q.pop();
                            found.push_back(k);
                            const auto& me = floors[k.chunk][k.z * 128 + k.x][k.i];
                            for (auto [dx, dz] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
                                int nx = k.x + dx, nz = k.z + dz;
                                int cx = (int)chunks[k.chunk].x, cz = (int)chunks[k.chunk].z;
                                if (nx < 0) --cx, nx += 128;
                                if (nx > 127) ++cx, nx -= 128;
                                if (nz < 0) --cz, nz += 128;
                                if (nz > 127) ++cz, nz -= 128;
                                if (cx < 0 || cx > 1 || cz < 0 || cz > 1) continue;
                                const int nc = index_of(cx, (int)chunks[k.chunk].y, cz);
                                const auto& column = floors[nc][nz * 128 + nx];
                                for (int j = 0; j < (int)column.size(); ++j) {
                                    const auto& n = column[j];
                                    if (n.area == WalkArea::None || std::abs(n.y - me.y) > 3) continue;
                                    if (n.gate != me.gate) continue; // Gates are shut
                                    if (std::min(n.y + n.clear, me.y + me.clear) - std::max(n.y, me.y) < 6) continue;
                                    if (area.emplace(Key{nc, nx, nz, j}, areas).second) q.push({nc, nx, nz, j});
                                }
                            }
                        }
                        const bool big = found.size() >= 30 && !floors[c][z * 128 + x][i].gate;
                        for (const auto& k : found) {
                            if (big)
                                keys.push_back(k);
                            else
                                area[k] = -1;
                        }
                        ++areas;
                    }
        const auto feet = [&](const Key& k) {
            const auto& c = chunks[k.chunk];
            return Vec3Mm{c.x * 32768 + k.x * 256 + 128, c.y * 32768 + floors[k.chunk][k.z * 128 + k.x][k.i].y * 128,
                          c.z * 32768 + k.z * 256 + 128};
        };
        const auto go = [&](Vec3Mm a, Vec3Mm b) {
            WalkQuery q;
            q.start_mm = a;
            q.goal_mm = b;
            const auto t = std::chrono::steady_clock::now();
            const auto w = mesh.find_way(q);
            way_us += ms_since(t) * 1000;
            ++ways;
            most_nodes = std::max(most_nodes, w.nodes);
            return w.found;
        };
        std::uint32_t r = static_cast<std::uint32_t>(seed);
        const auto rnd = [&] { return r = r * 1664525u + 1013904223u, static_cast<std::size_t>(r >> 8); };
        for (int n = 0; n < pairs_each && !keys.empty(); ++n) {
            const Key a = keys[rnd() % keys.size()], b = keys[(rnd() * 7919u) % keys.size()];
            const bool flood = area[a] == area[b], found = go(feet(a), feet(b));
            ++pairs;
            both += flood && found;
            flood_only += flood && !found;
            way_only += !flood && found;
            if (flood && !found && flood_only < 40)
                std::fprintf(stderr, "MISSING %d: (%d: %d %d %d) to (%d: %d %d %d)\n", seed, a.chunk, a.x, a.z, a.i, b.chunk, b.x, b.z, b.i);
            if (!flood && found && way_only < 40)
                std::fprintf(stderr, "EXTRA %d: (%d: %d %d %d) to (%d: %d %d %d)\n", seed, a.chunk, a.x, a.z, a.i, b.chunk, b.x, b.z, b.i);
        }
        // From room to room where the plans have a passage
        for (std::size_t i = 0; i < chunks.size(); ++i) {
            const auto p = world.ensure_plan(chunks[i].x, chunks[i].y, chunks[i].z);
            const auto place = [&](const runtime::ChunkPlan& q) {
                const Vec3Mm hub{q.coord.x * 32768 + (std::int64_t)(q.hub_lx * 1000), q.coord.y * 32768 + (std::int64_t)(q.floor_ly * 1000),
                                 q.coord.z * 32768 + (std::int64_t)(q.hub_lz * 1000)};
                return mesh.find_place(hub, 6000, 4000, 4000);
            };
            const auto from = place(*p);
            if (!from) {
                ++no_hub;
                std::fprintf(stderr, "NO PLACE %d (%d %d %d) kind %d water %d %.2f floor %.2f\n", seed, (int)chunks[i].x, (int)chunks[i].y,
                             (int)chunks[i].z, (int)p->archetype, p->has_water, p->water_ly, p->floor_ly);
                continue;
            }
            for (int side = 0; side < 2; ++side) {
                if (side == 0 ? !p->portal_e || chunks[i].x > 0 : !p->portal_s || chunks[i].z > 0) continue;
                const auto n = world.ensure_plan(chunks[i].x + (side == 0), chunks[i].y, chunks[i].z + (side == 1));
                const auto to = place(*n);
                if (!to) continue;
                ++hubs;
                const bool found = go(from->feet_mm, to->feet_mm);
                hub_ways += found;
                if (!found) {
                    WalkQuery q;
                    q.start_mm = from->feet_mm;
                    q.goal_mm = to->feet_mm;
                    q.gate_open = [](ChunkCoord3D, Vec3Mm) { return true; };
                    const auto open = mesh.find_way(q);
                    const Vec3Mm end = open.feet_mm.empty() ? from->feet_mm : open.feet_mm.back();
                    std::fprintf(stderr,
                                 "NO WAY %d (%d %d %d) side %d kinds %d %d gates %d %d with gates open %d, water %d %d: %lld %lld %lld to %lld %lld %lld, "
                                 "ends at %lld %lld %lld\n",
                                 seed, (int)chunks[i].x, (int)chunks[i].y, (int)chunks[i].z, side, (int)p->archetype, (int)n->archetype,
                                 p->has_portcullis_gate, n->has_portcullis_gate, open.found, p->has_water, n->has_water,
                                 (long long)from->feet_mm.x, (long long)from->feet_mm.y, (long long)from->feet_mm.z, (long long)to->feet_mm.x,
                                 (long long)to->feet_mm.y, (long long)to->feet_mm.z, (long long)end.x, (long long)end.y, (long long)end.z);
                    hub_floods += open.found;
                }
            }
        }
    }
    std::fprintf(stderr,
                 "SUM tiles %ld: ground %.1f ms, build %.1f ms each, most %.0f; most layers %d, regions left out %ld; pairs %ld: both %ld, flood only "
                 "%ld, way only %ld; %.0f us a way, most nodes %u; rooms without a place %ld; passages %ld, ways %ld, and %ld with open gates\n",
                 tiles, snap_ms / tiles, build_ms / tiles, most_ms, most_layers, beyond, pairs, both, flood_only, way_only, way_us / static_cast<double>(std::max(ways, 1l)),
                 most_nodes, no_hub, hubs, hub_ways, hub_floods);
    return 0;
}
