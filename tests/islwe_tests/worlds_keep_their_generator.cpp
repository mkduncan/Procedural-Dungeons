#include "test_harness.hpp"

#include "infinite_world.hpp"
#include "islwe/persistence/container_v2.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::InfiniteWorldStreamer;

// Whole numbers of a world, for one hash
struct Numbers {
    std::vector<std::uint8_t> bytes;

    void whole(std::int64_t v) {
        for (int i = 0; i < 8; ++i)
            bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(v) >> (8 * i)));
    }
    template <typename... T> void fine(T... v) { (whole(std::llround(static_cast<double>(v) * 1000.0)), ...); }
    void at(const Vec3Mm& p) {
        whole(p.x);
        whole(p.y);
        whole(p.z);
    }
    void box(const AabbMm& b) {
        at(b.min);
        at(b.max);
    }
    [[nodiscard]] std::string hash() const { return hex_encode(blake3_hash(bytes)); }
};

// The places and openings that the plan of a room has
void add_plan(Numbers& n, const runtime::ChunkPlan& p) {
    n.whole(static_cast<std::int64_t>(p.archetype));
    for (const bool open : {p.portal_w, p.portal_e, p.portal_down, p.portal_up, p.portal_n, p.portal_s})
        n.whole(open);
    n.fine(p.portal_w_u, p.portal_w_v, p.portal_w_r, p.portal_e_u, p.portal_e_v, p.portal_e_r);
    n.fine(p.portal_n_u, p.portal_n_v, p.portal_n_r, p.portal_s_u, p.portal_s_v, p.portal_s_r);
    n.fine(p.down_shaft_lx, p.down_shaft_lz, p.down_shaft_r, p.up_shaft_lx, p.up_shaft_lz, p.up_shaft_r);
    n.fine(p.hub_lx, p.hub_ly, p.hub_lz, p.hub_rx, p.hub_ry, p.hub_rz, p.floor_ly, p.water_ly);
    for (const bool has : {p.has_water, p.gas_hazard, p.has_portcullis_gate, p.has_secret_vault, p.has_settlement,
                           p.has_dungeon_plan, p.has_mine_plan, p.has_grammar_expansion, p.has_cave_skeleton,
                           p.has_boundary_contract, p.in_mega_cavern, p.is_quiet_transit})
        n.whole(has);
    n.fine(p.secret_vault_lx, p.secret_vault_ly, p.secret_vault_lz, p.secret_vault_r);
    n.whole(p.primary_mat_id);
    for (const Vec3Mm& lever : p.gate_levers_mm)
        n.at(lever);
    for (const Vec3Mm& thing : p.lock_things_mm)
        n.at(thing);
    for (const Vec3Mm& trap : p.room_traps_mm)
        n.at(trap);
    n.at(p.sluice_wheel_mm);
    n.box(p.csg_bounds_mm);
    for (const auto& lobe : p.secondary_lobes)
        n.fine(lobe.cx, lobe.cy, lobe.cz, lobe.rx, lobe.ry, lobe.rz);
    for (const auto* capsules : {&p.horiz_capsules, &p.spiral_ramps, &p.vertical_shafts, &p.solid_speleothems})
        for (const auto& c : *capsules)
            n.fine(c.ax, c.ay, c.az, c.bx, c.by, c.bz, c.ra, c.rb, c.floor_a, c.floor_b);
    for (const auto& s : p.speleothems) {
        n.at(s.anchor_mm);
        n.at(s.tip_mm);
        n.whole(s.base_radius_mm);
    }
    for (const auto& c : p.prop_colliders) {
        n.whole(static_cast<std::int64_t>(c.shape));
        n.at(c.local_mm);
        n.at(c.half_extents_mm);
    }
    for (const auto& l : p.lights)
        n.fine(l.lx, l.ly, l.lz, l.radius, l.r, l.g, l.b, l.intensity);
}

// What one sees of a world around a room, without digging: 200 rooms with their places and openings, and 27 points of
// the rock in each
std::string rock_around(InfiniteWorldStreamer& st, ChunkCoord3D home) {
    Numbers n;
    std::size_t rooms = 0;
    for (std::int64_t z = home.z - 2; z <= home.z + 2; ++z)
        for (std::int64_t y = home.y - 2; y <= home.y + 2; ++y)
            for (std::int64_t x = home.x - 4; x <= home.x + 3; ++x) {
                const auto plan = st.ensure_plan(x, y, z);
                CHECK(plan != nullptr);
                if (!plan) return {};
                add_plan(n, *plan);
                ++rooms;
                for (std::int64_t i = 0; i < 27; ++i) {
                    std::uint16_t stone = 0u;
                    const Vec3Mm p{x * kChunkExtentMm + 5'461 + i % 3 * 10'923,
                                   y * kChunkExtentMm + 5'461 + i / 3 % 3 * 10'923,
                                   z * kChunkExtentMm + 5'461 + i / 9 * 10'923};
                    n.fine(st.eval_world_sdf_global_mm(p, &stone));
                    n.whole(stone);
                }
            }
    CHECK(rooms == 200u);
    return n.hash();
}

// Points in and around what the player dug
std::vector<Vec3Mm> dug_points(const world::World& w) {
    std::vector<Vec3Mm> out;
    for (const auto& [c, edits] : w.Dcal.sdf_edits)
        for (const auto& e : edits)
            for (std::int64_t i = 0; i < 125; ++i) {
                const std::int64_t step = std::max<std::int64_t>(e.radius_mm / 2, 100);
                out.push_back({c.x * kChunkExtentMm + e.local_center_mm.x + (i % 5 - 2) * step,
                               c.y * kChunkExtentMm + e.local_center_mm.y + (i / 5 % 5 - 2) * step,
                               c.z * kChunkExtentMm + e.local_center_mm.z + (i / 25 - 2) * step});
            }
    return out;
}

struct OldSave {
    const char* file;
    const char* rock; // rock_around() in 3.6.0, and the hash of its rock at dug_points()
    const char* dug;
};

// Worlds in which somebody dug, saved by the packages of these releases. The hashes are those of 3.6.0; for 3.0.0,
// whose saves did not open from 3.2.1 to 3.6.0, those of 3.6.0 with the reader of this version.
constexpr std::array<OldSave, 5> kOldSaves = {{
    {"v233_dug.islwe", "d0f455cced07ef99b139621d628715c4cd0014d966ee13d43d99fbd44de5e124",
     "8b6d2dec1dd8443e0e34bc173a7d22bdff6991eeca7f69654c06d0e22c4ed2a3"},
    {"v300_dug.islwe", "e6640ad4e2df95a306e00ba779d9c859b7a9928de4736493580bf4087c1da284",
     "cd8ffbbc4dc0c19c0436c7ad44988efc74a97843f623fddba0ad2c68e897bd0a"},
    {"v330_dug.islwe", "97644f8df57d45db4497b60130488b5389041519ef95e1d2970e1c6da9eda62e",
     "4d23fcd77fe1c4eccd1dd170677a6edee042ddcc9a6f7abfc3f5cd8e0dd15174"},
    {"v350_dug.islwe", "f69310c3b430c75f59a60013a2e714cc20a83322bfb9c57faa8fc7cfaf27fd83",
     "b66ae39d59b507e48e719cb1899fd5afa08d127de8f1d6c91b0fa6c9821f87bb"},
    {"v360_dug.islwe", "cca7b20f035b30f6b6f9ea845dc0afe484868ac41a63367db9e891f8e2bc3f4a",
     "e4cecce190771e3ff414a800db03f4c53353de167acc888af6c83fcaa9da38c5"},
}};

// 6.AP A world that was begun with an earlier version has the rock, the places and the openings that it had in 3.6.0,
// and what its player dug is there (§7.4, §16.1.3).
void old_worlds_keep_their_rock(const std::filesystem::path& dir) {
    for (const OldSave& old : kOldSaves) {
        const auto file = dir / old.file;
        std::filesystem::copy_file(std::filesystem::path(ISLWE_TEST_FIXTURES_DIR) / old.file, file,
                                   std::filesystem::copy_options::overwrite_existing);
        const auto sc = persistence::open_or_migrate_world_container(file);
        CHECK_MSG(sc.has_value(), old.file);
        if (!sc) continue;
        auto w = sc->load_world_snapshot();
        const auto ps = sc->load_player_state();
        CHECK_MSG(w.has_value() && ps.has_value(), old.file);
        if (!w || !ps) continue;
        const auto t0 = std::chrono::steady_clock::now();
        InfiniteWorldStreamer st(*w, 0u, 0u, 1'024u);
        const ChunkCoord3D home{floor_div(ps->pos.x_mm, kChunkExtentMm), floor_div(ps->pos.y_mm, kChunkExtentMm),
                                floor_div(ps->pos.z_mm, kChunkExtentMm)};
        const std::string rock = rock_around(st, home);

        const auto points = dug_points(*w);
        std::vector<float> before;
        before.reserve(points.size());
        for (const Vec3Mm& p : points)
            before.push_back(st.eval_world_sdf_global_mm(p));
        st.sync_world_edits_from_dcal(*w, true);
        Numbers n;
        std::size_t opened = 0;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const float now = st.eval_world_sdf_global_mm(points[i]);
            n.fine(now);
            opened += before[i] < 0.0f && now > 0.0f;
        }
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
        std::cout << "[INFO] 6.AP " << old.file << ": rock " << rock << ", dug " << n.hash() << ", " << opened << "/"
                  << points.size() << " points opened, " << ms.count() << " ms\n";
        CHECK_MSG(rock == old.rock, std::string("6.AP ") + old.file + " has the rock " + rock);
        CHECK_MSG(opened >= 20u && n.hash() == old.dug, std::string("6.AP ") + old.file + ": " +
                                                            std::to_string(opened) + " points are open, with " +
                                                            n.hash());
    }
}

// --- What follows needs 3.7.0 ---

std::vector<std::uint8_t> bytes_of(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool names(const persistence::SaveContainer& sc, const Blake3Hash& bundle) {
    return std::equal(bundle.begin(), bundle.end(), std::begin(sc.header().generator_bundle_hash));
}

world::World new_world(const Seed128& seed, config::WorldGenerator generator) {
    return world::World::create(seed, *config::resolve_rule_stack("default", seed, generator));
}

// 6.AQ A save names the generators that made its world, and keeps them when it is written again.
void saves_name_their_generator(const std::filesystem::path& dir) {
    using config::WorldGenerator;
    const Seed128 seed = seed128_from_u64(0ull, 777ull);
    const auto file = dir / "names_its_generator.islwe";
    for (const auto g : {WorldGenerator::V300, WorldGenerator::V370}) {
        const world::World w = new_world(seed, g);
        CHECK(w.generator() == g && InfiniteWorldStreamer(w, 1u, 0u, 64u).generator() == g);
        std::filesystem::remove(file);
        {
            auto sc = persistence::SaveContainer::create_new(file, w);
            CHECK(sc.has_value() && names(*sc, persistence::generator_bundle_hash(g)));
            CHECK(sc.has_value() && sc->save_world_snapshot(w, true).has_value());
            // The world of the same seed from other generators does not go into it.
            const auto other = g == WorldGenerator::V300 ? WorldGenerator::V370 : WorldGenerator::V300;
            const auto before = bytes_of(file);
            CHECK(sc.has_value() && !sc->save_world_snapshot(new_world(seed, other), true).has_value());
            CHECK(bytes_of(file) == before);
        }
        const auto sc = persistence::SaveContainer::open_existing(file);
        CHECK(sc.has_value() && names(*sc, persistence::generator_bundle_hash(g)));
        const auto loaded = sc ? sc->load_world_snapshot() : Result<world::World>(std::unexpected(sc.error()));
        CHECK(loaded.has_value() && loaded->generator() == g &&
              loaded->compute_authoritative_hash() == w.compute_authoritative_hash());

        // A name that does not fit what the world says of itself: the file is damaged.
        auto raw = bytes_of(file);
        const auto other = g == WorldGenerator::V300 ? WorldGenerator::V370 : WorldGenerator::V300;
        const Blake3Hash wrong = persistence::generator_bundle_hash(other);
        std::copy(wrong.begin(), wrong.end(), raw.begin() + 0x58);
        encode_u32_le(raw.data() + 0x0B8, crc32c(std::span<const std::uint8_t>(raw.data(), 0x0B8)));
        const auto odd = persistence::SaveContainer::open_from_bytes(raw);
        CHECK(!odd || !odd->load_world_snapshot().has_value());
    }
    // A new world is made by the newest generators, and 3.6.0 wrote the other name.
    CHECK(new_world(seed, config::kNewestGenerator).generator() == WorldGenerator::V370);
    CHECK(config::resolve_rule_stack("default", seed)->identity.generator_epoch == 4u);
    CHECK(persistence::default_generator_bundle_hash() == persistence::generator_bundle_hash(WorldGenerator::V370));
    CHECK(persistence::generator_bundle_hash(WorldGenerator::V300) ==
          blake3_hash("ISLWE/GENERATOR-BUNDLE/v3.0.0|geology=6|sdf=v3-solid-neg|ticks=120khz|checkpoint=WLD5"));
    std::filesystem::remove(file);
}

// 6.AR A world whose generators this version does not have is refused by name, and its file is left as it is.
void unknown_generators_are_refused(const std::filesystem::path& dir) {
    const Seed128 seed = seed128_from_u64(0ull, 42ull);
    const auto file = dir / "from_a_later_version.islwe";
    std::filesystem::remove(file);
    world::World w = new_world(seed, config::kNewestGenerator);
    {
        auto sc = persistence::SaveContainer::create_new(
            file, w.Omega.world_id, seed, {}, blake3_hash("ISLWE/GENERATOR-BUNDLE/v4.0.0|of a later version"));
        CHECK(sc.has_value() && sc->save_world_snapshot(w, true).has_value());
    }
    const auto before = bytes_of(file);
    auto sc = persistence::open_or_migrate_world_container(file);
    CHECK(sc.has_value());
    if (!sc) return;
    const auto loaded = sc->load_world_snapshot();
    CHECK(!loaded.has_value() && loaded.error().code == persistence::kUnknownGenerator);
    const auto written = sc->save_world_snapshot(w, true);
    CHECK(!written.has_value() && written.error().code == persistence::kUnknownGenerator);
    CHECK(!before.empty() && bytes_of(file) == before);
    std::filesystem::remove(file);
}

} // namespace

void worlds_keep_their_generator(const std::filesystem::path& dir) {
    saves_name_their_generator(dir);
    unknown_generators_are_refused(dir);
}

void old_worlds_keep_what_they_have(const std::filesystem::path& dir) {
    old_worlds_keep_their_rock(dir);
}

} // namespace islwe::tests
