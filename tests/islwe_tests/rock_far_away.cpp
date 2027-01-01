#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/core/spatial.hpp"
#include "islwe/geometry/sparse_volume.hpp"
#include "islwe/geometry/surface_nets.hpp"
#include "islwe/release_support/release_support.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define ISLWE_TEST_UNDER_SANITIZER 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define ISLWE_TEST_UNDER_SANITIZER 1
#endif

namespace islwe::tests {

namespace {

using geometry::SdfEditDelta;
using geometry::SdfEditKind;
using geometry::SparseChunkVolume;
using runtime::InfiniteWorldStreamer;

bool same_edit(const SdfEditDelta& a, const SdfEditDelta& b) {
    return a.kind == b.kind && a.local_center_mm == b.local_center_mm && a.half_extents_mm == b.half_extents_mm &&
           a.radius_mm == b.radius_mm && a.mat_id == b.mat_id && a.flags == b.flags && a.tick == b.tick;
}

bool same_surface(const geometry::SurfaceNetMesh& a, const geometry::SurfaceNetMesh& b) {
    return a.indices == b.indices && std::equal(a.vertices.begin(), a.vertices.end(), b.vertices.begin(),
                                                b.vertices.end(), [](const auto& p, const auto& q) {
                                                    return p.x == q.x && p.y == q.y && p.z == q.z && p.nx == q.nx &&
                                                           p.ny == q.ny && p.nz == q.nz && p.mat_id == q.mat_id;
                                                });
}

// 5.23a What is packed comes back to the last bit, distances out of range and the edits that made it among it.
void a_packed_volume_comes_back() {
    std::mt19937_64 draw(20270101u);
    const auto within = [&](std::int64_t from, std::int64_t to) {
        return from + static_cast<std::int64_t>(draw() % static_cast<std::uint64_t>(to - from + 1));
    };
    for (int round = 0; round < 6; ++round) {
        const std::int64_t wild = round == 5 ? 400 : 1; // At the end a field that no voxel can hold
        const auto base = [&](Vec3Mm p) {
            const double x = static_cast<double>(p.x) * 0.001, z = static_cast<double>(p.z) * 0.001;
            return wild * (p.y - 12'000 + std::llround(900.0 * std::sin(x) + 700.0 * std::cos(1.3 * z)));
        };
        SparseChunkVolume volume;
        for (int i = 0; i < (round == 4 ? 70 : 8); ++i) {
            SdfEditDelta e{};
            e.kind = static_cast<SdfEditKind>(i % 5);
            e.local_center_mm = {within(0, kChunkExtentMm - 1), within(9'000, 15'000), within(0, kChunkExtentMm - 1)};
            e.half_extents_mm = {within(300, 2'000), within(300, 1'500), within(300, 2'000)};
            e.radius_mm = static_cast<std::int32_t>(within(300, 2'000));
            e.mat_id = static_cast<std::uint16_t>(e.kind == SdfEditKind::CarveSphere ? 0 : within(0, 900));
            e.flags = static_cast<std::uint32_t>(within(0, 0xFFFFFFFFLL));
            e.tick = within(-5, 1'000'000'000'000LL);
            volume.apply_edit(e, base);
        }
        const auto again = SparseChunkVolume::unpack(volume.pack());
        const auto& edits = volume.edit_log();
        CHECK_MSG(
            again->serialize_compacted_bricks({}) == volume.serialize_compacted_bricks({}) &&
                again->materialized_brick_count() == volume.materialized_brick_count() &&
                std::equal(edits.begin(), edits.end(), again->edit_log().begin(), again->edit_log().end(), same_edit),
            "5.23a a packed volume comes back as another one in round " + std::to_string(round));
    }
}

// 5.23b The player digs, goes away and comes back. Far away the changed rock takes a fraction of its memory, and it is
// the same for whoever asks for it there, and when the player is back.
void dug_rock_lies_packed_far_away() {
    InfiniteWorldStreamer st(seed128_from_u64(0ull, 42ull), 2u, 0u, 256u);
    st.set_walk_tiles(true);
    runtime::FpsControllerState ctrl{};
    ctrl.free_fly = true;
    float lx = 16.384f, ly = 12.0f, lz = 16.384f;
    st.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
    for (int i = 0; i < 8; ++i) {
        SdfEditDelta dig{};
        dig.kind = i % 3 == 2 ? SdfEditKind::DepositTalus : SdfEditKind::CarveSphere;
        dig.local_center_mm = {2'000 + 4'300 * i, 10'500,
                               14'000 + 500 * i}; // The last one reaches into the next chunk.
        dig.radius_mm = 1'500;
        dig.mat_id = dig.kind == SdfEditKind::DepositTalus ? std::uint16_t{1} : std::uint16_t{0};
        st.apply_chunk_edit({0, 0, 0}, dig);
    }
    const auto rock = [&] {
        std::vector<float> all;
        for (std::int64_t x = 200; x < 36'000; x += 700)
            for (std::int64_t y = 8'000; y < 14'000; y += 500)
                for (std::int64_t z = 11'000; z < 21'000; z += 700)
                    all.push_back(st.eval_world_sdf_global_mm({x, y, z}));
        return all;
    };
    const auto go_until = [&](ChunkCoord3D c, bool packed) {
        st.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, true, true);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (std::chrono::steady_clock::now() < until) {
            st.update_player(lx, ly, lz, 0.0f, 0.0f, 0.0f, true, true);
            st.step_living_entities(lx, ly, lz, ctrl, 0.05f);
            const auto m = st.edit_memory();
            if (packed ? m.chunks == 0u : m.packed_chunks == 0u) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    };
    const std::vector<float> dug = rock();
    const auto drawn = st.extract_chunk_raw_surface({0, 0, 0});
    const auto walkable = st.build_walk_tile(st.walk_ground_of({0, 0, 0}))->hash();
    const auto here = st.edit_memory();
    const bool goes = go_until({9, 0, 0}, true);
    const auto away = st.edit_memory();
    // A worker that builds its mesh or its walkable tile there unpacks it for itself.
    const bool same_drawn = same_surface(st.extract_chunk_raw_surface({0, 0, 0}), drawn);
    const bool same_walkable = st.build_walk_tile(st.walk_ground_of({0, 0, 0}))->hash() == walkable;
    const bool stays_packed = st.edit_memory().packed_chunks == away.packed_chunks;
    const bool comes = go_until({2, 0, 0}, false);
    const bool same_near = rock() == dug;
    const bool goes_again = go_until({9, 0, 0}, true);
    const bool same_from_afar = rock() == dug;
    std::cout << "[INFO] 5.23b changed rock of " << here.chunks << " chunks takes " << here.bytes / 1024u
              << " KiB, and far away " << away.packed_bytes / 1024u << "\n";
    CHECK_MSG(here.chunks == 2u && here.packed_chunks == 0u && goes && away.packed_chunks == 2u &&
                  away.packed_bytes * 4u < here.bytes,
              "5.23b changed rock of " + std::to_string(here.chunks) + " chunks takes " + std::to_string(here.bytes) +
                  " bytes, and far away " + std::to_string(away.packed_bytes) + " for " +
                  std::to_string(away.packed_chunks));
    CHECK_MSG(!drawn.indices.empty() && same_drawn && same_walkable && stays_packed,
              "5.23b dug rock far away: its mesh is the same as near by " + std::to_string(same_drawn) +
                  ", its walkable tile " + std::to_string(same_walkable) + ", and the rock stays packed " +
                  std::to_string(stays_packed));
    CHECK_MSG(comes && same_near && goes_again && same_from_afar,
              "5.23b dug rock is another one after the player was away: unpacked " + std::to_string(comes) +
                  ", the same near by " + std::to_string(same_near) + ", packed again " + std::to_string(goes_again) +
                  ", the same from afar " + std::to_string(same_from_afar));
}

// 5.23c What is let go of between small things that stay goes back to the system.
void free_memory_goes_back() {
#if defined(__GLIBC__) && !defined(ISLWE_TEST_UNDER_SANITIZER)
    constexpr std::size_t kBlocks = 2'000u, kBlockBytes = 48u * 1024u;
    constexpr std::uint64_t kMiB = 1024u * 1024u;
    release_support::give_free_memory_back(); // What the tests before this one left
    const std::uint64_t before = release_support::process_working_set_bytes();
    std::vector<std::vector<std::uint8_t>> go, stay;
    for (std::size_t i = 0; i < kBlocks; ++i) {
        go.emplace_back(kBlockBytes, std::uint8_t{1});
        stay.emplace_back(64u, std::uint8_t{1});
    }
    go.clear();
    const std::uint64_t kept = release_support::process_working_set_bytes();
    const auto from = std::chrono::steady_clock::now();
    release_support::give_free_memory_back();
    const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - from;
    const std::uint64_t after = release_support::process_working_set_bytes();
    std::cout << "[INFO] 5.23c of " << kBlocks * kBlockBytes / 1024u << " KiB that were let go of "
              << (kept - std::min(kept, after)) / 1024u << " go back in " << took.count() << " ms\n";
    CHECK_MSG(stay.size() == kBlocks && kept > before + 24u * kMiB && after < before + 8u * kMiB,
              "5.23c the process held " + std::to_string(before / 1024u) + " KiB, holds " +
                  std::to_string(kept / 1024u) + " KiB, and " + std::to_string(after / 1024u) +
                  " after free memory went back");
#endif
}

// 5.23d A world ends, or moves its origin, while a worker packs its rock. Both use what the walkers know of that rock,
// and the sanitizer for threads says whether they do so at the same time.
void a_world_ends_while_its_rock_is_packed() {
    constexpr int kWorlds = 6;
    int packing = 0;
    for (int i = 0; i < kWorlds; ++i) {
        InfiniteWorldStreamer st(seed128_from_u64(0ull, 42ull), 2u, 0u, 256u);
        st.set_walk_tiles(true);
        runtime::FpsControllerState ctrl{};
        ctrl.free_fly = true;
        float lx = 16.384f, ly = 12.0f, lz = 16.384f;
        st.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        for (const std::int64_t c : {0, 1, 2, 3}) {
            SdfEditDelta dig{};
            dig.kind = SdfEditKind::CarveSphere;
            dig.local_center_mm = {16'000, 12'000, 16'000};
            dig.radius_mm = 3'000;
            st.apply_chunk_edit({c, 0, 0}, dig);
        }
        st.teleport_to_chunk(9, 0, 0, lx, ly, lz, true, true);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (st.edit_memory().packed_chunks == 0u && std::chrono::steady_clock::now() < until) {
            st.update_player(lx, ly, lz, 0.0f, 0.0f, 0.0f, true, true);
            st.step_living_entities(lx, ly, lz, ctrl, 0.05f);
        }
        st.update_player(lx, ly, lz, 0.0f, 0.0f, 0.0f, true, true);
        packing += st.edit_memory().chunks > 0u;
        if (i % 2 == 0) st.shift_macro(1, 0, 0, true);
    }
    CHECK_MSG(packing >= kWorlds / 2, "5.23d only " + std::to_string(packing) + " worlds ended while rock was packed");
}

} // namespace

// 5.23 What the player changed in the rock does not fill the memory of a long game, and stays as it is (§1.3, §7.1).
void rock_far_away() {
    a_packed_volume_comes_back();
    dug_rock_lies_packed_far_away();
    free_memory_goes_back();
    a_world_ends_while_its_rock_is_packed();
}

} // namespace islwe::tests
