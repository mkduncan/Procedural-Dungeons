#include "islwe/generation/constraint_coordinator.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace islwe::generation::constructed {

namespace {

inline std::uint32_t all_transforms_mask() noexcept {
    constexpr std::array<MotifTransformBit, 14> kAllBits = {
        MotifTransformBit::Aged,
        MotifTransformBit::Collapsed,
        MotifTransformBit::Burned,
        MotifTransformBit::Flooded,
        MotifTransformBit::Frozen,
        MotifTransformBit::Looted,
        MotifTransformBit::Reoccupied,
        MotifTransformBit::Fortified,
        MotifTransformBit::Overgrown,
        MotifTransformBit::AcidCorroded,
        MotifTransformBit::ExcavatedThrough,
        MotifTransformBit::PartiallyBuried,
        MotifTransformBit::ConvertedToNewUse,
        MotifTransformBit::Contaminated,
    };
    std::uint32_t mask = 0u;
    for (MotifTransformBit bit : kAllBits)
        mask |= static_cast<std::uint32_t>(bit);
    return mask;
}

[[nodiscard]] std::int64_t sat_add_i64(std::int64_t a, std::int64_t b) noexcept {
    if (b > 0 && a > (std::numeric_limits<std::int64_t>::max)() - b) {
        return (std::numeric_limits<std::int64_t>::max)();
    }
    if (b < 0 && a < (std::numeric_limits<std::int64_t>::min)() - b) {
        return (std::numeric_limits<std::int64_t>::min)();
    }
    return a + b;
}

[[nodiscard]] std::int64_t sat_sub_i64(std::int64_t a, std::int64_t b) noexcept {
    if (b < 0 && a > (std::numeric_limits<std::int64_t>::max)() + b) {
        return (std::numeric_limits<std::int64_t>::max)();
    }
    if (b > 0 && a < (std::numeric_limits<std::int64_t>::min)() + b) {
        return (std::numeric_limits<std::int64_t>::min)();
    }
    return a - b;
}

[[nodiscard]] std::int64_t abs_diff_i64(std::int64_t a, std::int64_t b) noexcept {
    return (a >= b) ? (a - b) : (b - a);
}

[[nodiscard]] bool try_parse_lock_i64(const std::string& json, std::int64_t& out) noexcept {
    if (json.empty()) return false;
    auto skip_ws = [&](std::size_t i) -> std::size_t {
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\n' || json[i] == '\r'))
            ++i;
        return i;
    };
    std::size_t pos = skip_ws(0u);
    if (pos >= json.size()) return false;
    const bool is_object = (json[pos] == '{');
    if (is_object) {
        const auto key_pos = json.find("\"value\"", pos);
        if (key_pos == std::string::npos) return false;
        const auto colon = json.find(':', key_pos + 7u);
        if (colon == std::string::npos) return false;
        pos = skip_ws(colon + 1u);
    }
    if (pos >= json.size()) return false;
    const char* begin = json.data() + pos;
    const char* end = json.data() + json.size();
    std::int64_t parsed = 0;
    const auto [ptr, ec] = std::from_chars(begin, end, parsed);
    if (ec != std::errc{}) return false;
    std::size_t tail = static_cast<std::size_t>(ptr - json.data());
    tail = skip_ws(tail);
    if (is_object && tail < json.size() && json[tail] == '}') {
        tail = skip_ws(tail + 1u);
    }
    if (tail != json.size() && json[tail] != ',' && json[tail] != '}') return false;
    out = parsed;
    return true;
}

[[nodiscard]] std::string format_hex_u64(std::uint64_t v) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(16u, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kHex[v & 0xFu];
        v >>= 4u;
    }
    return out;
}

[[nodiscard]] std::string make_unique_anchor_kind(std::uint32_t motif_id, std::uint64_t res_id) {
    return "unique_motif:" + std::to_string(motif_id) + ":" + format_hex_u64(res_id);
}

void update_socket_states_in_place(MotifInstance& inst) noexcept {
    const std::uint32_t m = inst.applied_transform_mask;
    const bool collapsed_or_buried = (m & (static_cast<std::uint32_t>(MotifTransformBit::Collapsed) |
                                           static_cast<std::uint32_t>(MotifTransformBit::PartiallyBuried) |
                                           static_cast<std::uint32_t>(MotifTransformBit::Frozen))) != 0u;
    const bool excavated = (m & static_cast<std::uint32_t>(MotifTransformBit::ExcavatedThrough)) != 0u;
    for (auto& s : inst.sockets) {
        if (collapsed_or_buried && !excavated && !s.socket.mandatory) {
            s.blocked = true;
            s.effective_capability_mask = 0u;
        } else {
            s.blocked = false;
            s.effective_capability_mask = s.socket.capability_mask;
        }
    }
}

void sync_instance_sockets(MotifInstance& inst, const MotifDefinition& def) {
    if (inst.sockets.empty() && !def.sockets.empty()) {
        inst.sockets.reserve(def.sockets.size());
        for (const auto& s : def.sockets) {
            inst.sockets.push_back(MotifSocketState{s, false, s.capability_mask});
        }
    }
    update_socket_states_in_place(inst);
}

bool apply_transform_pod(MotifInstance& inst, const MotifDefinition& def, MotifTransformBit bit,
                         std::uint64_t epoch) noexcept {
    const std::uint32_t mask = static_cast<std::uint32_t>(bit);
    const std::uint32_t base_recipe = (def.geometry_recipe_id != 0u) ? def.geometry_recipe_id : (inst.motif_id * 100u);
    if (mask == 0u) {
        if (inst.effective_recipe_id == 0u) inst.effective_recipe_id = base_recipe;
        return true;
    }
    if ((def.allowed_transform_mask & mask) == 0u) return false;
    inst.applied_transform_mask |= mask;
    if (epoch > inst.provenance_epoch) inst.provenance_epoch = epoch;
    if (inst.semantic_graph_id == 0u) inst.semantic_graph_id = def.semantic_graph_id;
    inst.effective_recipe_id = base_recipe ^ ((inst.applied_transform_mask & 0xFFFFu) << 16);

    switch (bit) {
    case MotifTransformBit::Burned:
        inst.soot_deposit_u16 = std::max<std::uint16_t>(inst.soot_deposit_u16, 40'960u);
        break;
    case MotifTransformBit::Aged:
        inst.soot_deposit_u16 = std::max<std::uint16_t>(inst.soot_deposit_u16, 8'192u);
        inst.corrosion_deposit_u16 = std::max<std::uint16_t>(inst.corrosion_deposit_u16, 12'288u);
        break;
    case MotifTransformBit::Collapsed:
    case MotifTransformBit::PartiallyBuried:
        inst.talus_deposit_u16 = std::max<std::uint16_t>(inst.talus_deposit_u16, 49'152u);
        break;
    case MotifTransformBit::Flooded:
        inst.wetness_deposit_u16 = std::max<std::uint16_t>(inst.wetness_deposit_u16, 57'344u);
        break;
    case MotifTransformBit::Frozen:
        inst.wetness_deposit_u16 = std::max<std::uint16_t>(inst.wetness_deposit_u16, 49'152u);
        break;
    case MotifTransformBit::AcidCorroded:
    case MotifTransformBit::Contaminated:
        inst.corrosion_deposit_u16 = std::max<std::uint16_t>(inst.corrosion_deposit_u16, 45'056u);
        break;
    case MotifTransformBit::Overgrown:
        inst.overgrowth_u16 = std::max<std::uint16_t>(inst.overgrowth_u16, 36'864u);
        break;
    case MotifTransformBit::Fortified:
    case MotifTransformBit::Reoccupied:
    case MotifTransformBit::ConvertedToNewUse:
        inst.talus_deposit_u16 = std::min<std::uint16_t>(inst.talus_deposit_u16, 16'384u);
        break;
    default:
        break;
    }

    update_socket_states_in_place(inst);
    return true;
}

[[nodiscard]] bool motif_has_tag(const MotifDefinition& def, std::string_view tag) noexcept {
    for (const auto& t : def.tags) {
        if (t == tag) return true;
    }
    return false;
}

[[nodiscard]] const MotifDefinition* find_catalog_motif(const std::vector<MotifDefinition>& catalog, std::uint32_t id,
                                                        std::size_t fallback_idx) noexcept {
    for (const auto& m : catalog) {
        if (m.id == id) return &m;
    }
    if (catalog.empty()) return nullptr;
    return &catalog[fallback_idx % catalog.size()];
}

[[nodiscard]] Blake3Hash hash_solver_state(const std::vector<ConstraintVar>& vars) {
    std::vector<std::uint8_t> buf(vars.size() * 16u);
    for (std::size_t i = 0; i < vars.size(); ++i) {
        encode_u64_le(buf.data() + i * 16u + 0u, vars[i].var_id);
        encode_i64_le(buf.data() + i * 16u + 8u, vars[i].value);
    }
    return blake3_hash(buf);
}

[[nodiscard]] bool hard_satisfied(const HardConstraint& hc,
                                  const std::unordered_map<std::uint64_t, std::size_t>& idx_map,
                                  const std::vector<ConstraintVar>& vars) noexcept {
    const auto ia = idx_map.find(hc.var_a);
    const auto ib = idx_map.find(hc.var_b);
    if (ia == idx_map.end() || ib == idx_map.end()) return false;
    const std::int64_t va = vars[ia->second].value;
    const std::int64_t vb = vars[ib->second].value;
    const std::int64_t delta = (hc.var_a == hc.var_b) ? va : (vb - va);
    if (hc.is_equality) {
        return delta == hc.min_delta;
    }
    return delta >= hc.min_delta && delta <= hc.max_delta;
}

} // namespace

bool check_motif_preconditions(const MotifPreconditions& pre, geology::DepthRegime regime, std::uint8_t rock_id,
                               std::int32_t slope_q16, std::uint8_t water_state, std::int32_t rock_gsi,
                               std::uint8_t tech_tier) noexcept {
    const std::uint8_t reg_idx = static_cast<std::uint8_t>(regime);
    if (reg_idx >= 6u) return false;
    const std::uint8_t reg_bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(reg_idx));
    if ((pre.depth_regime_mask & reg_bit) == 0u) return false;
    if (rock_id == 0u || rock_id > 12u) return false;
    const std::uint32_t rock_bit = static_cast<std::uint32_t>(1u) << static_cast<unsigned>(rock_id - 1u);
    if ((pre.rock_unit_mask & rock_bit) == 0u) return false;
    if (slope_q16 < 0 || slope_q16 > pre.max_slope_q16) return false;
    if (water_state == 0u || (pre.water_state_mask & water_state) == 0u) return false;
    if (rock_gsi < pre.min_gsi) return false;
    if (tech_tier < pre.min_tech_tier) return false;
    return true;
}

bool apply_motif_transform(MotifInstance& inst, const MotifDefinition& def, MotifTransformBit bit,
                           std::uint64_t epoch) noexcept {
    return apply_transform_pod(inst, def, bit, epoch);
}

bool apply_motif_transform(MotifInstance& inst, const MotifDefinition& def, MotifTransformBit bit, std::uint64_t epoch,
                           world::World* world, ChunkCoord3D chunk) {
    sync_instance_sockets(inst, def);
    if (!apply_transform_pod(inst, def, bit, epoch)) return false;
    update_socket_states_in_place(inst);

    if (world != nullptr) {
        auto& patch = world->M.chunks[chunk];
        patch.chunk = chunk;
        patch.wetness_u16 = std::max(patch.wetness_u16, inst.wetness_deposit_u16);
        patch.soot_u16 = std::max(patch.soot_u16, inst.soot_deposit_u16);
        patch.oxidation_u16 = std::max(patch.oxidation_u16, inst.corrosion_deposit_u16);
        patch.flowstone_sheen_u16 =
            std::max<std::uint16_t>(patch.flowstone_sheen_u16, static_cast<std::uint16_t>(inst.overgrowth_u16 / 2u));

        const std::uint32_t mask = static_cast<std::uint32_t>(bit);
        const Vec3Mm chunk_orig{chunk.x * kChunkExtentMm, chunk.y * kChunkExtentMm, chunk.z * kChunkExtentMm};
        Vec3Mm edit_local_center{16'384LL, 12'000LL, 16'384LL};
        if (inst.origin_mm.x != 0LL || inst.origin_mm.y != 0LL || inst.origin_mm.z != 0LL) {
            edit_local_center.x =
                std::clamp<std::int64_t>(inst.origin_mm.x - chunk_orig.x, 2'048LL, kChunkExtentMm - 2'048LL);
            edit_local_center.y =
                std::clamp<std::int64_t>(inst.origin_mm.y - chunk_orig.y, 2'048LL, kChunkExtentMm - 2'048LL);
            edit_local_center.z =
                std::clamp<std::int64_t>(inst.origin_mm.z - chunk_orig.z, 2'048LL, kChunkExtentMm - 2'048LL);
        }
        auto append_edit = [&](geometry::SdfEditKind kind, std::uint16_t mat_id, Vec3Mm half_extents) {
            auto& vec = world->Dcal.sdf_edits[chunk];
            for (const auto& e : vec) {
                if (e.kind == kind && e.flags == mask && e.tick == static_cast<std::int64_t>(epoch)) return;
            }
            geometry::SdfEditDelta ed{};
            ed.kind = kind;
            ed.local_center_mm = edit_local_center;
            ed.half_extents_mm = half_extents;
            ed.radius_mm = 1'600;
            ed.mat_id = mat_id;
            ed.flags = mask;
            ed.tick = static_cast<std::int64_t>(epoch);
            vec.push_back(ed);
        };

        if (bit == MotifTransformBit::Collapsed || bit == MotifTransformBit::PartiallyBuried) {
            append_edit(geometry::SdfEditKind::DepositTalus, 2u, Vec3Mm{1'800LL, 900LL, 1'800LL});
        } else if (world->generator() >= config::WorldGenerator::V370) {
            // The place of a motif is a point high in the air of its room. The room lays a heap down onto its floor,
            // but masonry stayed there in mid-air.
            return true;
        } else if (bit == MotifTransformBit::Fortified || bit == MotifTransformBit::Reoccupied) {
            append_edit(geometry::SdfEditKind::PlaceMasonry, 5u, Vec3Mm{1'400LL, 1'800LL, 1'400LL});
        } else if (bit == MotifTransformBit::ExcavatedThrough) {
            append_edit(geometry::SdfEditKind::CarveBox, 0u, Vec3Mm{1'500LL, 1'600LL, 1'500LL});
        }
    }
    return true;
}

bool apply_historical_motif_event(MotifInstance& inst, const MotifDefinition& def, HistoricalMotifEvent event,
                                  std::uint64_t epoch, world::World* world, ChunkCoord3D chunk) {
    std::array<MotifTransformBit, 3> seq{MotifTransformBit::Pristine, MotifTransformBit::Pristine,
                                         MotifTransformBit::Pristine};
    std::size_t count = 0u;
    switch (event) {
    case HistoricalMotifEvent::Fire:
        seq = {MotifTransformBit::Burned, MotifTransformBit::Aged, MotifTransformBit::Pristine};
        count = 2u;
        break;
    case HistoricalMotifEvent::RoofCollapse:
        seq = {MotifTransformBit::Collapsed, MotifTransformBit::PartiallyBuried, MotifTransformBit::Pristine};
        count = 2u;
        break;
    case HistoricalMotifEvent::Flood:
        seq = {MotifTransformBit::Flooded, MotifTransformBit::AcidCorroded, MotifTransformBit::Pristine};
        count = 2u;
        break;
    case HistoricalMotifEvent::Freeze:
        seq = {MotifTransformBit::Frozen, MotifTransformBit::Pristine, MotifTransformBit::Pristine};
        count = 1u;
        break;
    case HistoricalMotifEvent::Abandonment:
        seq = {MotifTransformBit::Aged, MotifTransformBit::Looted, MotifTransformBit::Overgrown};
        count = 3u;
        break;
    case HistoricalMotifEvent::SettlementGrowth:
        seq = {MotifTransformBit::Reoccupied, MotifTransformBit::Fortified, MotifTransformBit::ConvertedToNewUse};
        count = 3u;
        break;
    }

    bool any_applied = false;
    for (std::size_t i = 0; i < count; ++i) {
        if ((def.allowed_transform_mask & static_cast<std::uint32_t>(seq[i])) != 0u) {
            if (apply_motif_transform(inst, def, seq[i], epoch, world, chunk)) {
                any_applied = true;
            }
        }
    }
    return any_applied;
}

std::uint64_t derive_unique_motif_reservation_id(WorldId world_id, std::uint32_t motif_id) noexcept {
    std::array<std::uint8_t, 36> msg{};
    constexpr std::array<char, 16> kTag{'I', 'S', 'L', 'W', 'E', '/', 'U', 'N', 'I', 'Q', 'U', 'E', '_', 'M', 'O', 'T'};
    for (std::size_t i = 0; i < 16u; ++i)
        msg[i] = static_cast<std::uint8_t>(kTag[i]);
    encode_u64_le(msg.data() + 16u, world_id.hi);
    encode_u64_le(msg.data() + 24u, world_id.lo);
    encode_u32_le(msg.data() + 32u, motif_id);
    const Blake3Hash h = blake3_hash(msg);
    std::uint64_t out = 0u;
    for (std::size_t i = 0; i < 8u; ++i) {
        out |= static_cast<std::uint64_t>(h[i]) << (8u * i);
    }
    return out;
}

bool is_unique_motif_reserved(const world::SpatialAnchorChannel& anchors, WorldId world_id, std::uint32_t motif_id) {
    const std::string needle =
        make_unique_anchor_kind(motif_id, derive_unique_motif_reservation_id(world_id, motif_id));
    for (const auto& a : anchors.anchors) {
        if (a.kind == needle) return true;
    }
    return false;
}

const std::vector<MotifDefinition>& builtin_motif_catalog() {
    static const std::vector<MotifDefinition> kCatalog = [] {
        const std::uint32_t xforms = all_transforms_mask();
        std::vector<MotifDefinition> v;
        auto add_motif = [&](std::uint32_t id, std::vector<std::string> tags, std::uint32_t unique_max, std::int64_t w,
                             std::int64_t h, std::int64_t d, MotifPreconditions pre) {
            std::sort(tags.begin(), tags.end());
            MotifDefinition m{};
            m.id = id;
            m.version = 3u;
            m.tags = std::move(tags);
            m.max_global_count = unique_max;
            m.selection_weight_u32 = 100u;
            m.reservation_bounds = AabbMm{Vec3Mm{-w / 2, 0LL, -d / 2}, Vec3Mm{w / 2, h, d / 2}};
            m.preconditions = pre;
            const std::int32_t sock_w = (id == 102u || id == 103u || id == 104u) ? 1'800 : 1'600;
            m.sockets = {
                SemanticSocket{1u, Vec3Mm{w / 2, 0LL, 0LL}, {0, 0}, sock_w, 2'600, 0x07u, true},
                SemanticSocket{2u, Vec3Mm{-w / 2, 0LL, 0LL}, {0, 0}, sock_w, 2'600, 0x07u, false},
            };
            m.semantic_graph_id = id * 10u;
            m.geometry_recipe_id = id * 100u;
            m.allowed_transform_mask = xforms;
            m.ecology_compat_mask = 0xFFu;
            v.push_back(std::move(m));
        };

        // 101..106: Program Roots (preserving indices 0..5)
        add_motif(101u, {"mine_collar_headframe"}, 0u, 5'400, 6'400, 5'400, {0x3Fu, 0xFFFu, 32'768, 0x03u, 32, 1u});
        add_motif(102u, {"settlement_commons_hall"}, 0u, 7'200, 5'200, 6'400, {0x1Fu, 0xFFFu, 20'000, 0x03u, 42, 1u});
        add_motif(103u, {"sunken_sanctuary_nave"}, 1u, 8'000, 6'800, 8'000, {0x1Fu, 0xFFFu, 16'384, 0x07u, 50, 2u});
        add_motif(104u, {"warden_bastion_gate"}, 0u, 5'600, 5'600, 5'600, {0x3Fu, 0xFFFu, 24'576, 0x03u, 55, 2u});
        add_motif(105u, {"catacomb_ossuary_galleries"}, 0u, 6'000, 4'200, 6'000,
                  {0x1Fu, 0xFFFu, 20'000, 0x03u, 40, 1u});
        add_motif(106u, {"aqueduct_capstan_lock"}, 0u, 5'800, 4'800, 5'200, {0x1Fu, 0xFFFu, 16'384, 0x0Eu, 48, 2u});

        // 107..118: Sub-motifs for cultural programs & deliberate maze opt-in
        add_motif(107u, {"ore_haulage_drift"}, 0u, 5'000, 3'600, 4'800, {0x3Fu, 0xFFFu, 32'768, 0x03u, 30, 1u});
        add_motif(108u, {"timbered_extraction_stope"}, 0u, 5'200, 4'000, 5'200, {0x3Fu, 0xFFFu, 32'768, 0x03u, 28, 1u});
        add_motif(109u, {"ventilation_raise_shaft"}, 0u, 4'200, 5'400, 4'200, {0x3Fu, 0xFFFu, 32'768, 0x0Fu, 32, 1u});
        add_motif(110u, {"cistern_reservoir_vault"}, 0u, 5'600, 4'600, 5'600, {0x1Fu, 0xFFFu, 20'000, 0x0Fu, 40, 1u});
        add_motif(111u, {"kiln_smithy_terrace"}, 0u, 5'000, 4'200, 5'000, {0x1Fu, 0xFFFu, 20'000, 0x03u, 40, 1u});
        add_motif(112u, {"market_gallery_bridge"}, 0u, 5'400, 4'000, 4'800, {0x3Fu, 0xFFFu, 24'576, 0x07u, 40, 1u});
        add_motif(113u, {"submerged_cloister_arcade"}, 0u, 5'200, 4'400, 5'200, {0x1Fu, 0xFFFu, 16'384, 0x0Fu, 45, 2u});
        add_motif(114u, {"reliquary_apse_rotunda"}, 0u, 4'800, 4'800, 4'800, {0x1Fu, 0xFFFu, 20'000, 0x07u, 42, 1u});
        add_motif(115u, {"tidal_bell_campanile"}, 0u, 4'600, 5'800, 4'600, {0x1Fu, 0xFFFu, 16'384, 0x07u, 48, 2u});
        add_motif(116u, {"pillared_casemate_gallery"}, 0u, 5'200, 4'400, 5'200, {0x3Fu, 0xFFFu, 24'576, 0x03u, 40, 1u});
        add_motif(117u, {"armory_counterweight_keep"}, 0u, 5'200, 5'000, 5'200, {0x3Fu, 0xFFFu, 24'576, 0x03u, 50, 2u});
        add_motif(118u, {"catacomb_deliberate_maze_ossuary", "DeliberateMaze"}, 0u, 5'800, 3'800, 5'800,
                  {0x1Fu, 0xFFFu, 20'000, 0x03u, 38, 1u});
        return v;
    }();
    return kCatalog;
}

Result<GrammarExpansionResult> expand_attributed_grammar(const GrammarSiteContext& site, CulturalProgramKind program,
                                                         const std::vector<MotifDefinition>& catalog,
                                                         const world::LockChannel& locks,
                                                         world::SpatialAnchorChannel& anchors,
                                                         std::uint64_t expected_snapshot_gen,
                                                         std::uint64_t current_snapshot_gen, SolveBudget budget) {
    if (expected_snapshot_gen != current_snapshot_gen) {
        return std::unexpected(Error{FailureKind::StaleSnapshot, "CONSTRUCT-STALE-SNAPSHOT",
                                     "Grammar expansion aborted due to stale world snapshot generation"});
    }
    if (catalog.empty()) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "CONSTRUCT-EMPTY-CATALOG", "Motif catalog is empty"});
    }

    struct NodeRule {
        const char* role;
        std::uint32_t motif_id;
        Vec3Mm base_offset_mm;
        std::uint8_t caps;
        bool hard_locked;
        std::int64_t min_clearance_mm;
    };
    struct ProgramProduction {
        GrammarProduction meta;
        std::array<NodeRule, 4> nodes;
    };

    std::vector<ProgramProduction> productions = {
        {GrammarProduction{10u, 10u, 0u, CulturalProgramKind::MiningColony, 101u, true, false},
         {{{"program_root", 101u, {0LL, 0LL, 0LL}, 0x01u, true, 1600},
           {"haulage_gallery", 107u, {7'800LL, 0LL, 0LL}, 0x01u, false, 1400},
           {"extraction_stope", 108u, {0LL, 0LL, 7'600LL}, 0x03u, false, 1200},
           {"ventilation_raise", 109u, {-7'800LL, 0LL, 0LL}, 0x05u, true, 1200}}}},
        {GrammarProduction{20u, 10u, 0u, CulturalProgramKind::SubterraneanHold, 102u, true, false},
         {{{"program_root", 102u, {0LL, 0LL, 0LL}, 0x01u, true, 1800},
           {"cistern_vault", 110u, {8'200LL, 0LL, 0LL}, 0x01u, false, 1400},
           {"smithy_terrace", 111u, {0LL, 0LL, 8'000LL}, 0x01u, false, 1400},
           {"market_bridge", 112u, {-8'200LL, 0LL, 0LL}, 0x01u, true, 1600}}}},
        {GrammarProduction{30u, 10u, 0u, CulturalProgramKind::SunkenSanctuary, 103u, false, false},
         {{{"program_root", 103u, {0LL, 0LL, 0LL}, 0x03u, true, 1800},
           {"cloister_arcade", 113u, {8'800LL, 0LL, 0LL}, 0x03u, false, 1400},
           {"reliquary_rotunda", 114u, {0LL, 0LL, 8'600LL}, 0x01u, false, 1400},
           {"tidal_bell_tower", 115u, {-8'800LL, 0LL, 0LL}, 0x03u, true, 1400}}}},
        {GrammarProduction{40u, 10u, 0u, CulturalProgramKind::WardenFortress, 104u, false, false},
         {{{"program_root", 104u, {0LL, 0LL, 0LL}, 0x01u, true, 1800},
           {"casemate_gallery", 116u, {8'000LL, 0LL, 0LL}, 0x01u, false, 1500},
           {"counterweight_keep", 117u, {0LL, 0LL, 7'800LL}, 0x01u, false, 1500},
           {"portal_bastion_bridge", 112u, {-8'000LL, 0LL, 0LL}, 0x01u, true, 1600}}}},
        {GrammarProduction{51u, 12u, 0u, CulturalProgramKind::BurialCatacomb, 105u, false, true},
         {{{"program_root", 105u, {0LL, 0LL, 0LL}, 0x01u, true, 1400},
           {"deliberate_maze_ossuary", 118u, {7'800LL, 0LL, 0LL}, 0x01u, false, 1100},
           {"reliquary_rotunda", 114u, {0LL, 0LL, 7'600LL}, 0x01u, false, 1200},
           {"catacomb_cistern", 110u, {-7'800LL, 0LL, 0LL}, 0x03u, true, 1200}}}},
        {GrammarProduction{50u, 10u, 1u, CulturalProgramKind::BurialCatacomb, 105u, false, false},
         {{{"program_root", 105u, {0LL, 0LL, 0LL}, 0x01u, true, 1400},
           {"ossuary_apse", 114u, {7'800LL, 0LL, 0LL}, 0x01u, false, 1200},
           {"ossuary_cistern", 110u, {0LL, 0LL, 7'600LL}, 0x01u, false, 1200},
           {"casemate_watch", 116u, {-7'800LL, 0LL, 0LL}, 0x01u, true, 1200}}}},
        {GrammarProduction{60u, 10u, 0u, CulturalProgramKind::AqueductLock, 106u, false, false},
         {{{"program_root", 106u, {0LL, 0LL, 0LL}, 0x03u, true, 1600},
           {"cistern_basin", 110u, {8'000LL, 0LL, 0LL}, 0x03u, false, 1400},
           {"submerged_arcade", 113u, {0LL, 0LL, 7'800LL}, 0x03u, false, 1400},
           {"relief_vent_shaft", 109u, {-8'000LL, 0LL, 0LL}, 0x05u, true, 1200}}}},
    };

    // Sort productions by canonical ALG-CONSTRUCT-GRAPH-GRAMMAR-v3 tie-break key:
    // (priority_class DESC, production_id ASC, candidate_ordinal ASC)
    std::stable_sort(productions.begin(), productions.end(),
                     [](const ProgramProduction& a, const ProgramProduction& b) {
                         if (a.meta.priority_class != b.meta.priority_class) {
                             return a.meta.priority_class > b.meta.priority_class;
                         }
                         if (a.meta.production_id != b.meta.production_id) {
                             return a.meta.production_id < b.meta.production_id;
                         }
                         return a.meta.candidate_ordinal < b.meta.candidate_ordinal;
                     });

    std::array<std::uint8_t, 28> scope{};
    encode_i64_le(scope.data() + 0, site.chunk.x);
    encode_i64_le(scope.data() + 8, site.chunk.y);
    encode_i64_le(scope.data() + 16, site.chunk.z);
    encode_u32_le(scope.data() + 24, static_cast<std::uint32_t>(program));

    Error last_error{FailureKind::InputValidation, "CONSTRUCT-PRECONDITIONS",
                     "Site failed MotifPreconditions for attributed cultural program"};

    for (const auto& prod : productions) {
        if (prod.meta.program != program) continue;
        if (prod.meta.requires_ventilation && !site.has_ventilation) {
            last_error =
                Error{FailureKind::InputValidation, "CONSTRUCT-VENTILATION", "Program requires active ventilation"};
            continue;
        }
        if (prod.meta.deliberate_maze && !site.allow_deliberate_maze) {
            last_error = Error{FailureKind::InputValidation, "CONSTRUCT-NO-MAZE",
                               "Generic mazes are prohibited unless DeliberateMaze is explicitly enabled"};
            continue;
        }

        // Verify preconditions + global uniqueness for ALL 4 candidate motifs before touching anchors
        std::array<const MotifDefinition*, 4> defs{};
        std::unordered_set<std::uint32_t> batch_unique_ids;
        bool all_ok = true;
        bool has_deliberate_maze_tag = false;
        for (std::size_t i = 0; i < 4u; ++i) {
            const auto& nr = prod.nodes[i];
            const MotifDefinition* def =
                find_catalog_motif(catalog, nr.motif_id, static_cast<std::size_t>(program) + i);
            if (!def) {
                all_ok = false;
                last_error = Error{FailureKind::InputValidation, "CONSTRUCT-MISSING-MOTIF", "Motif definition missing"};
                break;
            }
            if (motif_has_tag(*def, "DeliberateMaze")) {
                if (!site.allow_deliberate_maze) {
                    all_ok = false;
                    last_error = Error{FailureKind::InputValidation, "CONSTRUCT-NO-MAZE",
                                       "Generic mazes are prohibited unless DeliberateMaze is explicitly enabled"};
                    break;
                }
                has_deliberate_maze_tag = true;
            }
            if (!check_motif_preconditions(def->preconditions, site.depth_regime, site.rock_id, site.slope_q16,
                                           site.water_state, site.rock_gsi, site.tech_tier)) {
                all_ok = false;
                last_error = Error{FailureKind::InputValidation, "CONSTRUCT-PRECONDITIONS",
                                   "Site failed MotifPreconditions for attributed cultural program"};
                break;
            }
            for (const auto& s : def->sockets) {
                if (s.mandatory && (s.width_mm < nr.min_clearance_mm || s.width_mm < 900 || s.height_mm < 1'800)) {
                    all_ok = false;
                    last_error = Error{FailureKind::InputValidation, "CONSTRUCT-SOCKET-CLEARANCE",
                                       "Motif mandatory socket failed clearance requirement"};
                    break;
                }
            }
            if (!all_ok) break;
            if (def->max_global_count == 1u) {
                if (!batch_unique_ids.insert(def->id).second ||
                    is_unique_motif_reserved(anchors, site.world_id, def->id)) {
                    all_ok = false;
                    last_error = Error{FailureKind::UnsatisfiableConstraint, "CONSTRUCT-UNIQUE-MOTIF-EXHAUSTED",
                                       "World-unique motif already reserved for this WorldId"};
                    break;
                }
            }
            defs[i] = def;
        }
        if (!all_ok) continue;

        // Bound bidirectional constraints across root + wing separations & socket clearances
        std::vector<ConstraintVar> cv;
        std::vector<HardConstraint> hc;
        std::vector<SoftObjective> so;
        cv.push_back(ConstraintVar{1u, 0, 0, 0, 1, true, site.channel_id,
                                   derive_stable_id(site.world_key, "ISLWE/CONSTRUCT/NODE", scope, 0u)});
        for (std::uint32_t i = 1u; i < 4u; ++i) {
            const std::int64_t def_dist = std::max<std::int64_t>(abs_diff_i64(prod.nodes[i].base_offset_mm.x, 0LL),
                                                                 abs_diff_i64(prod.nodes[i].base_offset_mm.z, 0LL));
            const StableId tid = derive_stable_id(site.world_key, "ISLWE/CONSTRUCT/NODE", scope, i);
            cv.push_back(ConstraintVar{i + 1u, def_dist, 6'800, 12'000, 200, false, site.channel_id, tid});
            hc.push_back(HardConstraint{10u + i, 2u, 1u, i + 1u, 6'800, 12'000, false, site.channel_id, tid, 1001u, i});
            so.push_back(SoftObjective{20u + i, 1u, i + 1u, def_dist, site.channel_id, tid, 1001u, i});
        }

        SolveReport rep = solve_constraints(std::move(cv), std::move(hc), std::move(so), locks, expected_snapshot_gen,
                                            current_snapshot_gen, budget, 1001u);
        if (rep.outcome != SolveOutcome::Converged) {
            last_error = Error{FailureKind::UnsatisfiableConstraint, "CONSTRUCT-SOLVER-FAILED",
                               "ConstraintCoordinator failed to converge attributed grammar layout"};
            continue;
        }

        auto st = derive_philox_stream(site.world_key, "ISLWE/CONSTRUCT/GRAMMAR", scope, prod.meta.production_id);

        GrammarExpansionResult res{};
        res.program = program;
        res.deliberate_maze_tag = has_deliberate_maze_tag || prod.meta.deliberate_maze;
        res.all_preconditions_met = true;
        res.constraint_report = std::move(rep);

        std::vector<world::SpatialAnchor> staged_anchors;
        staged_anchors.reserve(4u);
        bool anchor_conflict = false;

        for (std::uint32_t i = 0; i < 4u; ++i) {
            const auto w = philox4x32_10(st.counter, st.key);
            increment_philox_counter(st.counter);

            const MotifDefinition& def = *defs[i];
            Vec3Mm rel = prod.nodes[i].base_offset_mm;
            if (i > 0u && i < res.constraint_report.solved_vars.size()) {
                const std::int64_t solved_d = res.constraint_report.solved_vars[i].value;
                if (rel.x > 0)
                    rel.x = solved_d;
                else if (rel.x < 0)
                    rel.x = -solved_d;
                if (rel.z > 0)
                    rel.z = solved_d;
                else if (rel.z < 0)
                    rel.z = -solved_d;
            }
            const Vec3Mm node_pos{site.origin_mm.x + rel.x, site.origin_mm.y + rel.y, site.origin_mm.z + rel.z};
            const AabbMm box{
                Vec3Mm{node_pos.x + def.reservation_bounds.min.x, node_pos.y + def.reservation_bounds.min.y,
                       node_pos.z + def.reservation_bounds.min.z},
                Vec3Mm{node_pos.x + def.reservation_bounds.max.x, node_pos.y + def.reservation_bounds.max.y,
                       node_pos.z + def.reservation_bounds.max.z}};

            const StableId inst_id = derive_stable_id(site.world_key, "ISLWE/CONSTRUCT/NODE", scope, i);
            const std::uint64_t res_id = (def.max_global_count == 1u)
                                             ? derive_unique_motif_reservation_id(site.world_id, def.id)
                                             : ((static_cast<std::uint64_t>(site.world_id.hi ^ inst_id.hi) << 32) ^
                                                static_cast<std::uint64_t>(w[0]));

            const std::string anc_kind = (def.max_global_count == 1u) ? make_unique_anchor_kind(def.id, res_id)
                                                                      : (std::string("grammar:") + prod.nodes[i].role);
            world::SpatialAnchor anc{inst_id, anc_kind, box, 120u};

            if (anchors.intersects_any(anc.bounds)) {
                anchor_conflict = true;
                break;
            }
            for (const auto& prev_anc : staged_anchors) {
                if (prev_anc.bounds.intersects(anc.bounds)) {
                    anchor_conflict = true;
                    break;
                }
            }
            if (anchor_conflict) break;
            staged_anchors.push_back(anc);

            MotifInstance mi{};
            mi.instance_id = inst_id;
            mi.motif_id = def.id;
            mi.world_id = site.world_id;
            mi.reservation_id = res_id;
            mi.origin_mm = node_pos;
            mi.world_bounds = box;
            mi.provenance_epoch = site.epoch;
            mi.culture = site.culture;
            mi.semantic_graph_id = def.semantic_graph_id;
            mi.effective_recipe_id = def.geometry_recipe_id;
            sync_instance_sockets(mi, def);

            res.nodes.push_back(GrammarNode{i, prod.nodes[i].role, std::move(mi), prod.nodes[i].hard_locked});
            res.reserved_ids.push_back(res_id);
            if (i > 0u) {
                res.edges.push_back(GrammarEdge{0u, i, i, prod.nodes[i].caps});
            }
        }

        if (anchor_conflict) {
            last_error = Error{FailureKind::UnsatisfiableConstraint, "CONSTRUCT-ANCHOR-CONFLICT",
                               "Attributed grammar node conflicted with existing SpatialAnchorChannel reservation"};
            continue;
        }

        for (auto& sa : staged_anchors) {
            if (!anchors.try_reserve(sa)) {
                return std::unexpected(Error{FailureKind::UnsatisfiableConstraint, "CONSTRUCT-ANCHOR-CONFLICT",
                                             "Attributed grammar node conflicted during commit"});
            }
        }
        return res;
    }

    return std::unexpected(last_error);
}

Result<GrammarExpansionResult> expand_attributed_grammar(const GrammarSiteContext& site, CulturalProgramKind program,
                                                         world::SpatialAnchorChannel& anchors) {
    static const world::LockChannel kEmptyLocks{};
    return expand_attributed_grammar(site, program, builtin_motif_catalog(), kEmptyLocks, anchors, site.epoch,
                                     site.epoch, SolveBudget{});
}

SolveReport solve_constraints(std::vector<ConstraintVar> vars, std::vector<HardConstraint> hard_constraints,
                              std::vector<SoftObjective> soft_objectives, const world::LockChannel& locks,
                              std::uint64_t expected_snapshot_gen, std::uint64_t current_snapshot_gen,
                              SolveBudget budget, std::uint32_t algorithm_id) {
    SolveReport rep{};
    if (expected_snapshot_gen != current_snapshot_gen) {
        rep.outcome = SolveOutcome::StaleSnapshot;
        rep.solved_vars = std::move(vars);
        return rep;
    }

    budget.max_evaluations = std::clamp<std::uint32_t>(budget.max_evaluations, 1u, 4096u);
    budget.max_sweeps = std::clamp<std::uint32_t>(budget.max_sweeps, 1u, 64u);
    budget.max_candidates = std::clamp<std::uint32_t>(budget.max_candidates, 1u, 256u);

    std::sort(vars.begin(), vars.end(),
              [](const ConstraintVar& a, const ConstraintVar& b) { return a.var_id < b.var_id; });
    for (const auto& v : vars) {
        if (v.min_val > v.max_val) {
            rep.outcome = SolveOutcome::Unsatisfiable;
            rep.solved_vars = std::move(vars);
            return rep;
        }
    }
    std::unordered_map<std::uint64_t, std::size_t> idx_map;
    idx_map.reserve(vars.size());
    for (std::size_t i = 0; i < vars.size(); ++i) {
        vars[i].value = std::clamp<std::int64_t>(vars[i].value, vars[i].min_val, vars[i].max_val);
        vars[i].step = std::max<std::int64_t>(1LL, vars[i].step);
        idx_map[vars[i].var_id] = i;
    }

    // Apply Hard and Soft locks from LockChannel (§4.1 #21, §10.1)
    for (const auto& lk : locks.locks) {
        if (lk.strength == world::LockStrength::Advisory) continue;
        std::int64_t parsed_lock_val = 0;
        const bool has_lock_val = try_parse_lock_i64(lk.canonical_value_json, parsed_lock_val);
        for (auto& v : vars) {
            if (v.target_id == lk.scope_id || v.target_id == lk.lock_id) {
                if (lk.strength == world::LockStrength::Hard) {
                    if (has_lock_val) {
                        if (parsed_lock_val < v.min_val || parsed_lock_val > v.max_val) {
                            rep.outcome = SolveOutcome::Unsatisfiable;
                            rep.solved_vars = std::move(vars);
                            return rep;
                        }
                        v.value = parsed_lock_val;
                    }
                    v.hard_locked = true;
                } else if (lk.strength == world::LockStrength::Soft) {
                    const std::int64_t pref =
                        has_lock_val ? std::clamp<std::int64_t>(parsed_lock_val, v.min_val, v.max_val) : v.value;
                    soft_objectives.push_back(SoftObjective{lk.lock_id.lo, 240u, v.var_id, pref, v.channel_id,
                                                            lk.scope_id, algorithm_id, lk.lock_id.hi});
                }
            }
        }
    }

    const auto cmp_hard = [algorithm_id](const HardConstraint& a, const HardConstraint& b) {
        if (a.priority_class != b.priority_class) return a.priority_class > b.priority_class;
        if (a.constraint_id != b.constraint_id) return a.constraint_id < b.constraint_id;
        if (a.channel_id != b.channel_id) return a.channel_id < b.channel_id;
        if (a.target_id != b.target_id) return a.target_id < b.target_id;
        const std::uint32_t aa = (a.algorithm_id != 0u) ? a.algorithm_id : algorithm_id;
        const std::uint32_t ba = (b.algorithm_id != 0u) ? b.algorithm_id : algorithm_id;
        if (aa != ba) return aa < ba;
        return a.edge_id < b.edge_id;
    };
    std::sort(hard_constraints.begin(), hard_constraints.end(), cmp_hard);
    std::sort(soft_objectives.begin(), soft_objectives.end(),
              [algorithm_id](const SoftObjective& a, const SoftObjective& b) {
                  if (a.priority_class != b.priority_class) return a.priority_class > b.priority_class;
                  if (a.objective_id != b.objective_id) return a.objective_id < b.objective_id;
                  if (a.channel_id != b.channel_id) return a.channel_id < b.channel_id;
                  if (a.target_id != b.target_id) return a.target_id < b.target_id;
                  const std::uint32_t aa = (a.algorithm_id != 0u) ? a.algorithm_id : algorithm_id;
                  const std::uint32_t ba = (b.algorithm_id != 0u) ? b.algorithm_id : algorithm_id;
                  if (aa != ba) return aa < ba;
                  return a.edge_id < b.edge_id;
              });

    // Transitive multi-hop domain tightening (hard bounds are NEVER relaxed)
    std::vector<std::int64_t> fe_min(vars.size());
    std::vector<std::int64_t> fe_max(vars.size());
    for (std::size_t i = 0; i < vars.size(); ++i) {
        fe_min[i] = vars[i].hard_locked ? vars[i].value : vars[i].min_val;
        fe_max[i] = vars[i].hard_locked ? vars[i].value : vars[i].max_val;
    }
    for (const auto& hc : hard_constraints) {
        const auto ia_it = idx_map.find(hc.var_a);
        const auto ib_it = idx_map.find(hc.var_b);
        const std::int64_t lo = hc.min_delta;
        const std::int64_t hi = hc.is_equality ? hc.min_delta : hc.max_delta;
        if (ia_it == idx_map.end() || ib_it == idx_map.end() || lo > hi) {
            rep.outcome = SolveOutcome::Unsatisfiable;
            rep.violated_hard_constraints.push_back(hc.constraint_id);
            rep.solved_vars = std::move(vars);
            return rep;
        }
    }
    for (std::size_t pass = 0; pass < vars.size() + 2u; ++pass) {
        bool narrowed = false;
        for (const auto& hc : hard_constraints) {
            const std::size_t ia = idx_map[hc.var_a];
            const std::size_t ib = idx_map[hc.var_b];
            const std::int64_t lo = hc.min_delta;
            const std::int64_t hi = hc.is_equality ? hc.min_delta : hc.max_delta;
            if (ia == ib) {
                const std::int64_t nmin = std::max(fe_min[ia], lo);
                const std::int64_t nmax = std::min(fe_max[ia], hi);
                if (nmin != fe_min[ia] || nmax != fe_max[ia]) narrowed = true;
                fe_min[ia] = nmin;
                fe_max[ia] = nmax;
            } else {
                const std::int64_t bmin = std::max(fe_min[ib], sat_add_i64(fe_min[ia], lo));
                const std::int64_t bmax = std::min(fe_max[ib], sat_add_i64(fe_max[ia], hi));
                if (bmin != fe_min[ib] || bmax != fe_max[ib]) narrowed = true;
                fe_min[ib] = bmin;
                fe_max[ib] = bmax;

                const std::int64_t amin = std::max(fe_min[ia], sat_sub_i64(fe_min[ib], hi));
                const std::int64_t amax = std::min(fe_max[ia], sat_sub_i64(fe_max[ib], lo));
                if (amin != fe_min[ia] || amax != fe_max[ia]) narrowed = true;
                fe_min[ia] = amin;
                fe_max[ia] = amax;
            }
            if (fe_min[ia] > fe_max[ia] || fe_min[ib] > fe_max[ib]) {
                rep.outcome = SolveOutcome::Unsatisfiable;
                rep.violated_hard_constraints.push_back(hc.constraint_id);
                rep.solved_vars = std::move(vars);
                return rep;
            }
        }
        if (!narrowed) break;
    }

    std::vector<Blake3Hash> seen_digests;
    Blake3Hash prev_digest = hash_solver_state(vars);
    seen_digests.push_back(prev_digest);
    std::uint32_t total_candidates = 0u;

    for (std::uint32_t sweep = 0; sweep < budget.max_sweeps; ++sweep) {
        ++rep.sweeps_used;
        bool hard_changed = false;
        bool soft_changed = false;

        // 1. Project HARD constraints onto unlocked variables; NEVER relax hard predicates!
        for (const auto& hc : hard_constraints) {
            if (rep.evaluations_used >= budget.max_evaluations) {
                rep.outcome = SolveOutcome::BudgetExceeded;
                rep.final_state_digest = hash_solver_state(vars);
                rep.solved_vars = std::move(vars);
                return rep;
            }
            ++rep.evaluations_used;

            const auto ia_it = idx_map.find(hc.var_a);
            const auto ib_it = idx_map.find(hc.var_b);
            if (ia_it == idx_map.end() || ib_it == idx_map.end()) {
                rep.outcome = SolveOutcome::Unsatisfiable;
                rep.violated_hard_constraints.push_back(hc.constraint_id);
                rep.solved_vars = std::move(vars);
                return rep;
            }
            auto& va = vars[ia_it->second];
            auto& vb = vars[ib_it->second];
            if (hard_satisfied(hc, idx_map, vars)) continue;

            if (hc.var_a == hc.var_b) {
                const std::size_t ia = ia_it->second;
                if (va.hard_locked) {
                    rep.outcome = SolveOutcome::Unsatisfiable;
                    rep.violated_hard_constraints.push_back(hc.constraint_id);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }
                const std::int64_t lo = std::max(fe_min[ia], hc.min_delta);
                const std::int64_t hi = std::min(fe_max[ia], hc.is_equality ? hc.min_delta : hc.max_delta);
                if (lo > hi) {
                    rep.outcome = SolveOutcome::Unsatisfiable;
                    rep.violated_hard_constraints.push_back(hc.constraint_id);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }
                const std::int64_t target = std::clamp<std::int64_t>(va.value, lo, hi);
                if (target < va.min_val || target > va.max_val) {
                    rep.outcome = SolveOutcome::Unsatisfiable;
                    rep.violated_hard_constraints.push_back(hc.constraint_id);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }
                if (va.value != target) {
                    va.value = target;
                    hard_changed = true;
                }
            } else {
                const std::size_t ia = ia_it->second;
                const std::size_t ib = ib_it->second;
                const std::int64_t lo = hc.min_delta;
                const std::int64_t hi = hc.is_equality ? hc.min_delta : hc.max_delta;
                if (lo > hi) {
                    rep.outcome = SolveOutcome::Unsatisfiable;
                    rep.violated_hard_constraints.push_back(hc.constraint_id);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }
                if (!vb.hard_locked) {
                    const std::int64_t b_lo = std::max(fe_min[ib], sat_add_i64(va.value, lo));
                    const std::int64_t b_hi = std::min(fe_max[ib], sat_add_i64(va.value, hi));
                    if (b_lo <= b_hi) {
                        const std::int64_t clamped_b = std::clamp<std::int64_t>(vb.value, b_lo, b_hi);
                        if (vb.value != clamped_b) {
                            vb.value = clamped_b;
                            hard_changed = true;
                        }
                        continue;
                    }
                }
                if (!va.hard_locked) {
                    const std::int64_t a_lo = std::max(fe_min[ia], sat_sub_i64(vb.value, hi));
                    const std::int64_t a_hi = std::min(fe_max[ia], sat_sub_i64(vb.value, lo));
                    if (a_lo <= a_hi) {
                        const std::int64_t clamped_a = std::clamp<std::int64_t>(va.value, a_lo, a_hi);
                        if (va.value != clamped_a) {
                            va.value = clamped_a;
                            hard_changed = true;
                        }
                        continue;
                    }
                }
                if (!hard_satisfied(hc, idx_map, vars)) {
                    // Move both unlocked variables cleanly inside pre-propagated transitive feasible bounds [fe_min,
                    // fe_max]
                    if (!va.hard_locked && !vb.hard_locked) {
                        const std::int64_t clamped_a = std::clamp<std::int64_t>(va.value, fe_min[ia], fe_max[ia]);
                        const std::int64_t b_lo = std::max(fe_min[ib], sat_add_i64(clamped_a, lo));
                        const std::int64_t b_hi = std::min(fe_max[ib], sat_add_i64(clamped_a, hi));
                        if (b_lo <= b_hi) {
                            va.value = clamped_a;
                            vb.value = std::clamp<std::int64_t>(vb.value, b_lo, b_hi);
                            hard_changed = true;
                            continue;
                        }
                    }
                    rep.outcome = SolveOutcome::Unsatisfiable;
                    rep.violated_hard_constraints.push_back(hc.constraint_id);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }
            }
        }

        // Check all hard constraints before optimizing soft objectives
        bool all_hard_ok = true;
        rep.violated_hard_constraints.clear();
        for (const auto& hc : hard_constraints) {
            if (!hard_satisfied(hc, idx_map, vars)) {
                all_hard_ok = false;
                rep.violated_hard_constraints.push_back(hc.constraint_id);
            }
        }

        // 2. Quantized lexicographic soft objective refinement preserving ALL hard constraints & higher priorities
        if (all_hard_ok) {
            for (const auto& so : soft_objectives) {
                const auto it = idx_map.find(so.var_id);
                if (it == idx_map.end()) continue;
                const std::size_t v_idx = it->second;
                auto& v = vars[v_idx];
                if (v.hard_locked || v.value == so.target_value) continue;

                const std::int64_t dir = (so.target_value > v.value) ? +1LL : -1LL;
                const std::int64_t diff = abs_diff_i64(so.target_value, v.value);
                const std::int64_t delta = dir * std::min(diff, v.step);
                const std::int64_t old_v = v.value;
                const std::int64_t cand_v = std::clamp<std::int64_t>(old_v + delta, fe_min[v_idx], fe_max[v_idx]);
                if (cand_v == old_v) continue;

                if (total_candidates >= budget.max_candidates || rep.evaluations_used >= budget.max_evaluations) {
                    rep.outcome = SolveOutcome::BudgetExceeded;
                    rep.candidates_used = total_candidates;
                    rep.final_state_digest = hash_solver_state(vars);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }

                ++total_candidates;
                ++rep.evaluations_used;
                bool ok = true;
                for (const auto& higher_so : soft_objectives) {
                    if (higher_so.priority_class > so.priority_class && higher_so.var_id == v.var_id) {
                        if (abs_diff_i64(cand_v, higher_so.target_value) >
                            abs_diff_i64(old_v, higher_so.target_value)) {
                            ok = false;
                            break;
                        }
                    }
                }
                if (ok) {
                    v.value = cand_v;
                    for (const auto& hc : hard_constraints) {
                        if ((hc.var_a == v.var_id || hc.var_b == v.var_id) && !hard_satisfied(hc, idx_map, vars)) {
                            ok = false;
                            break;
                        }
                    }
                }
                if (ok) {
                    soft_changed = true;
                } else {
                    v.value = old_v;
                }
            }
        }

        const Blake3Hash cur_digest = hash_solver_state(vars);
        if (all_hard_ok && !hard_changed && !soft_changed) {
            rep.outcome = SolveOutcome::Converged;
            rep.candidates_used = total_candidates;
            rep.final_state_digest = cur_digest;
            rep.solved_vars = std::move(vars);
            std::vector<world::StateProposal> raw_proposals;
            raw_proposals.reserve(rep.solved_vars.size());
            for (std::size_t i = 0; i < rep.solved_vars.size(); ++i) {
                const auto& sv = rep.solved_vars[i];
                world::StateProposal prop{};
                prop.proposer_id = StableId{algorithm_id, sv.var_id};
                prop.scope_id = sv.target_id.is_null() ? StableId{sv.channel_id, sv.var_id} : sv.target_id;
                prop.priority = 100u;
                prop.sequence = i + 1u;
                prop.payload = "constraint_solver_var:" + std::to_string(sv.var_id) + ":" + std::to_string(sv.value);
                raw_proposals.push_back(std::move(prop));
            }
            auto resolved = world::resolve_proposals_deterministic(std::move(raw_proposals));
            rep.proposals = std::move(resolved.accepted);
            rep.rejected_proposals = std::move(resolved.rejected);
            return rep;
        }

        // Cycle check via per-sweep BLAKE3 state digest (§10.1 #2)
        if (cur_digest == prev_digest && !all_hard_ok) {
            rep.outcome = SolveOutcome::Unsatisfiable;
            rep.candidates_used = total_candidates;
            rep.final_state_digest = cur_digest;
            rep.solved_vars = std::move(vars);
            return rep;
        }
        for (std::size_t i = 0; i + 1u < seen_digests.size(); ++i) {
            if (seen_digests[i] == cur_digest) {
                rep.outcome = SolveOutcome::CycleDetected;
                rep.candidates_used = total_candidates;
                rep.final_state_digest = cur_digest;
                rep.solved_vars = std::move(vars);
                return rep;
            }
        }
        seen_digests.push_back(cur_digest);
        prev_digest = cur_digest;

        if (rep.evaluations_used >= budget.max_evaluations) {
            rep.outcome = SolveOutcome::BudgetExceeded;
            rep.candidates_used = total_candidates;
            rep.final_state_digest = cur_digest;
            rep.solved_vars = std::move(vars);
            return rep;
        }
    }

    rep.outcome = SolveOutcome::BudgetExceeded;
    rep.candidates_used = total_candidates;
    rep.final_state_digest = hash_solver_state(vars);
    rep.solved_vars = std::move(vars);
    return rep;
}

bool commit_constraint_proposals(SolveReport& report, world::World& world, bool exclusive_spatial) {
    if (report.outcome != SolveOutcome::Converged) return false;
    std::vector<world::StateProposal> pending = report.proposals;
    for (auto& p : pending) {
        if (exclusive_spatial && !p.conflict_aabb.empty()) p.exclusive = true;
    }
    auto resolved = world::resolve_proposals_deterministic(std::move(pending));
    report.proposals = std::move(resolved.accepted);
    report.rejected_proposals = std::move(resolved.rejected);

    for (const auto& p : report.proposals) {
        std::string fact_key = p.payload;
        std::string val_json = "{}";
        constexpr std::string_view kPrefix = "constraint_solver_var:";
        if (std::string_view(p.payload).starts_with(kPrefix)) {
            const std::size_t second_colon = p.payload.find(':', kPrefix.size());
            if (second_colon != std::string::npos) {
                const char* val_begin = p.payload.data() + second_colon + 1u;
                const char* val_end = p.payload.data() + p.payload.size();
                std::int64_t signed_val = 0LL;
                const auto [ptr, ec] = std::from_chars(val_begin, val_end, signed_val);
                if (ec == std::errc{} && ptr == val_end) {
                    fact_key = "constraint_solver_var";
                    val_json = std::to_string(signed_val);
                }
            }
        }
        world::ConstraintLock lk{};
        lk.lock_id = StableId{p.proposer_id.hi ^ p.scope_id.hi, p.proposer_id.lo ^ p.scope_id.lo};
        lk.scope_id = p.scope_id;
        lk.strength = world::LockStrength::Soft;
        lk.fact_key = std::move(fact_key);
        lk.canonical_value_json = std::move(val_json);
        lk.created_at = world.Omega.now;
        (void)world.H.add_lock(std::move(lk));
    }
    report.barrier_committed = true;
    return true;
}

} // namespace islwe::generation::constructed
