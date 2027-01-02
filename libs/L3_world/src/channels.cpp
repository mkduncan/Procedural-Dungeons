#include "islwe/world/channels.hpp"

#include <algorithm>
#include <bit>

namespace islwe::world {

namespace {

inline constexpr std::array<CultureProfile, 3> kReferenceCultures = {{
    {CultureId::Delver, "Delver", "Mining Guild", {"Khar-Dum", "Varn-Hold", "Durn-Delve"}, 0u, 0u, 92u, 110u, 8u, 5u},
    {CultureId::Deepfolk,
     "Deepfolk",
     "Cistern Conclave",
     {"Sael-Vora", "Thul-Nai", "Orel-Vein"},
     1u,
     1u,
     78u,
     123u,
     2u,
     10u},
    {CultureId::Wardens, "Wardens", "Vault Watch", {"Ironwatch", "Deepgate", "Stoneward"}, 2u, 2u, 84u, 98u, 9u, 16u},
}};

} // namespace

const std::array<CultureProfile, 3>& reference_cultures() noexcept {
    return kReferenceCultures;
}

const CultureProfile& culture_profile(CultureId id) noexcept {
    const auto idx = static_cast<std::size_t>(id);
    return (idx < kReferenceCultures.size()) ? kReferenceCultures[idx] : kReferenceCultures[0];
}

bool SpatialAnchorChannel::intersects_any(const AabbMm& box) const noexcept {
    for (const auto& a : anchors) {
        if (a.bounds.intersects(box)) return true;
    }
    return false;
}

bool SpatialAnchorChannel::try_reserve(const SpatialAnchor& anchor) {
    if (intersects_any(anchor.bounds)) return false;
    anchors.push_back(anchor);
    return true;
}

std::uint64_t HistoryChannel::append_event(WorldTime t, WorldEventType type, StableId actor, StableId target,
                                           ChunkCoord3D chunk, Vec3Mm pos, std::string summary) {
    const std::uint64_t seq = next_seq++;
    events.push_back(WorldEvent{seq, t, type, actor, target, chunk, pos, std::move(summary)});
    return seq;
}

ProposalResolution resolve_proposals_deterministic(std::vector<StateProposal> proposals) {
    // Strictly stable-sort by (priority DESC, proposer_id ASC, sequence ASC) (§4.2.1)
    std::stable_sort(proposals.begin(), proposals.end(), [](const StateProposal& a, const StateProposal& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        if (a.proposer_id != b.proposer_id) return a.proposer_id < b.proposer_id;
        return a.sequence < b.sequence;
    });

    ProposalResolution res{};
    std::vector<AabbMm> reserved_exclusive;
    for (auto& p : proposals) {
        bool conflict = false;
        const bool has_box = !p.conflict_aabb.empty();
        if (has_box) {
            // Reject ANY proposal (exclusive OR non-exclusive) overlapping an already-accepted exclusive == true AABB
            for (const auto& box : reserved_exclusive) {
                if (box.intersects(p.conflict_aabb)) {
                    conflict = true;
                    break;
                }
            }
        }
        if (conflict) {
            res.rejected.push_back(std::move(p));
        } else {
            if (has_box && p.exclusive) {
                reserved_exclusive.push_back(p.conflict_aabb);
            }
            res.accepted.push_back(std::move(p));
        }
    }
    return res;
}

Result<EntityHandle> ActiveEntityIndex::insert(ObjectId id) {
    if (id.is_null()) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_ACTIVE_IDX_NULL", "Null ObjectId cannot enter ActiveEntityIndex"});
    }
    if (id_to_handle_.find(id) != id_to_handle_.end()) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_ACTIVE_IDX_DUP", "Duplicate ObjectId in ActiveEntityIndex"});
    }
    std::uint32_t idx = 0u;
    if (!free_slots_.empty()) {
        idx = free_slots_.back();
        free_slots_.pop_back();
    } else {
        idx = static_cast<std::uint32_t>(slots_.size());
        slots_.push_back(Slot{});
    }
    auto& slot = slots_[idx];
    if (slot.generation == 0u) slot.generation = 1u;
    slot.object_id = id;
    slot.occupied = true;
    const EntityHandle handle{idx, slot.generation};
    id_to_handle_.emplace(id, handle);
    return handle;
}

bool ActiveEntityIndex::remove(ObjectId id) {
    const auto it = id_to_handle_.find(id);
    if (it == id_to_handle_.end()) return false;
    return remove(it->second);
}

bool ActiveEntityIndex::remove(EntityHandle h) {
    if (!is_valid(h)) return false;
    auto& slot = slots_[h.index];
    id_to_handle_.erase(slot.object_id);
    slot.object_id = ObjectId{};
    slot.occupied = false;
    ++slot.generation;
    if (slot.generation == 0u) slot.generation = 1u;
    free_slots_.push_back(h.index);
    return true;
}

EntityHandle ActiveEntityIndex::find_handle(ObjectId id) const noexcept {
    const auto it = id_to_handle_.find(id);
    return (it != id_to_handle_.end()) ? it->second : EntityHandle{};
}

ObjectId ActiveEntityIndex::find_object(EntityHandle h) const noexcept {
    return is_valid(h) ? slots_[h.index].object_id : ObjectId{};
}

bool ActiveEntityIndex::is_valid(EntityHandle h) const noexcept {
    if (h.is_null() || h.index >= slots_.size()) return false;
    const auto& slot = slots_[h.index];
    return slot.occupied && slot.generation == h.generation;
}

bool ActiveEntityIndex::contains(ObjectId id) const noexcept {
    return id_to_handle_.find(id) != id_to_handle_.end();
}

void ActiveEntityIndex::clear() noexcept {
    slots_.clear();
    free_slots_.clear();
    id_to_handle_.clear();
}

void EntitySoaTables::clear() noexcept {
    ids.clear();
    kinds.clear();
    positions.clear();
    velocities.clear();
    health_hp.clear();
    postures.clear();
    lantern_lit.clear();
    faction_ids.clear();
}

void EntitySoaTables::push_back_from(const EntityRecord& rec) {
    ids.push_back(rec.id);
    kinds.push_back(rec.kind);
    positions.push_back(rec.pos);
    velocities.push_back(rec.vel_mm_s);
    health_hp.push_back(rec.health_hp);
    postures.push_back(rec.posture);
    lantern_lit.push_back(rec.lantern_lit ? 1u : 0u);
    faction_ids.push_back(rec.faction_id);
}

void EntitySoaTables::update_from(std::size_t idx, const EntityRecord& rec) noexcept {
    if (idx >= ids.size()) return;
    ids[idx] = rec.id;
    kinds[idx] = rec.kind;
    positions[idx] = rec.pos;
    velocities[idx] = rec.vel_mm_s;
    health_hp[idx] = rec.health_hp;
    postures[idx] = rec.posture;
    lantern_lit[idx] = rec.lantern_lit ? 1u : 0u;
    faction_ids[idx] = rec.faction_id;
}

void EntitySoaTables::erase_at(std::size_t idx) {
    if (idx >= ids.size()) return;
    const auto off = static_cast<std::ptrdiff_t>(idx);
    ids.erase(ids.begin() + off);
    kinds.erase(kinds.begin() + off);
    positions.erase(positions.begin() + off);
    velocities.erase(velocities.begin() + off);
    health_hp.erase(health_hp.begin() + off);
    postures.erase(postures.begin() + off);
    lantern_lit.erase(lantern_lit.begin() + off);
    faction_ids.erase(faction_ids.begin() + off);
}

Result<EntityHandle> EntityChannel::spawn(EntityRecord rec) {
    auto hres = active_index.insert(rec.id);
    if (!hres) return std::unexpected(hres.error());
    const std::size_t dense = entities.size();
    entities.push_back(std::move(rec));
    soa.push_back_from(entities.back());
    if (hres->index >= handle_to_dense.size()) {
        handle_to_dense.resize(static_cast<std::size_t>(hres->index) + 1u, 0xFFFFFFFFu);
    }
    handle_to_dense[hres->index] = static_cast<std::uint32_t>(dense);
    return *hres;
}

bool EntityChannel::despawn(ObjectId id) {
    const EntityHandle h = active_index.find_handle(id);
    if (h.is_null() || h.index >= handle_to_dense.size()) return false;
    const std::uint32_t dense = handle_to_dense[h.index];
    if (dense >= entities.size()) return false;
    if (!active_index.remove(h)) return false;
    handle_to_dense[h.index] = 0xFFFFFFFFu;
    entities.erase(entities.begin() + static_cast<std::ptrdiff_t>(dense));
    soa.erase_at(dense);
    for (std::size_t i = dense; i < entities.size(); ++i) {
        const EntityHandle eh = active_index.find_handle(entities[i].id);
        if (!eh.is_null() && eh.index < handle_to_dense.size()) {
            handle_to_dense[eh.index] = static_cast<std::uint32_t>(i);
        }
    }
    return true;
}

EntityRecord* EntityChannel::find_mut(ObjectId id) noexcept {
    const EntityHandle h = active_index.find_handle(id);
    if (h.is_null() || h.index >= handle_to_dense.size()) return nullptr;
    const std::uint32_t dense = handle_to_dense[h.index];
    return (dense < entities.size()) ? &entities[dense] : nullptr;
}

const EntityRecord* EntityChannel::find(ObjectId id) const noexcept {
    const EntityHandle h = active_index.find_handle(id);
    if (h.is_null() || h.index >= handle_to_dense.size()) return nullptr;
    const std::uint32_t dense = handle_to_dense[h.index];
    return (dense < entities.size()) ? &entities[dense] : nullptr;
}

void EntityChannel::sync_soa_at(std::size_t dense_idx) noexcept {
    if (dense_idx < entities.size()) soa.update_from(dense_idx, entities[dense_idx]);
}

void EntityChannel::sync_from_entities() {
    active_index.clear();
    soa.clear();
    handle_to_dense.clear();
    for (std::size_t i = 0; i < entities.size(); ++i) {
        const auto hres = active_index.insert(entities[i].id);
        soa.push_back_from(entities[i]);
        if (hres) {
            if (hres->index >= handle_to_dense.size()) {
                handle_to_dense.resize(static_cast<std::size_t>(hres->index) + 1u, 0xFFFFFFFFu);
            }
            handle_to_dense[hres->index] = static_cast<std::uint32_t>(i);
        }
    }
}

void ActiveEntityIndex::rebuild_from(std::span<const EntityRecord> records) {
    clear();
    for (const auto& rec : records) {
        if (const auto inserted = insert(rec.id); !inserted) {
            continue;
        }
    }
}

std::vector<std::uint8_t> serialize_event_stub(const EventStub& stub) {
    std::vector<std::uint8_t> out;
    out.reserve(kEventStubBaseWireBytes + stub.parent_event_seqs.size() * 8u + stub.live_object_ids.size() * 16u);
    append_stable_id_le(out, stub.world_id);
    append_stable_id_le(out, stub.branch_id);
    append_u64_le(out, stub.original_event_seq);
    append_u16_le(out, stub.event_type);
    append_u16_le(out, 0u); // reserved MUST be 0 on wire (§16.1.3 #2)
    append_i64_le(out, stub.semantic_tick_v3);
    append_stable_id_le(out, stub.scope_id);
    append_stable_id_le(out, stub.summary_anchor_id);
    out.insert(out.end(), stub.compacted_range_blake3.begin(), stub.compacted_range_blake3.end());
    append_u32_le(out, static_cast<std::uint32_t>(stub.parent_event_seqs.size()));
    for (std::uint64_t pseq : stub.parent_event_seqs) {
        append_u64_le(out, pseq);
    }
    append_u32_le(out, static_cast<std::uint32_t>(stub.live_object_ids.size()));
    for (const auto& oid : stub.live_object_ids) {
        append_stable_id_le(out, oid);
    }
    return out;
}

Result<EventStub> deserialize_event_stub(std::span<const std::uint8_t> bytes, std::size_t* consumed_out) {
    if (bytes.size() < kEventStubBaseWireBytes) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "E_STUB_SHORT", "EventStub buffer shorter than 124-byte base"});
    }
    EventStub s{};
    const std::uint8_t* p = bytes.data();
    s.world_id = decode_stable_id_le(p + 0);
    s.branch_id = decode_stable_id_le(p + 16);
    s.original_event_seq = decode_u64_le(p + 32);
    s.event_type = decode_u16_le(p + 40);
    s.reserved = decode_u16_le(p + 42);
    if (s.reserved != 0u) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "E_STUB_RESERVED", "EventStub reserved field must be zero"});
    }
    s.semantic_tick_v3 = decode_i64_le(p + 44);
    s.scope_id = decode_stable_id_le(p + 52);
    s.summary_anchor_id = decode_stable_id_le(p + 68);
    std::copy_n(p + 84, 32u, s.compacted_range_blake3.begin());
    const std::uint32_t parent_count = decode_u32_le(p + 116);
    std::size_t off = 120u;
    if (static_cast<std::size_t>(parent_count) > (bytes.size() - off - 4u) / 8u) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "E_STUB_PARENTS", "EventStub parent_count exceeds buffer"});
    }
    s.parent_event_seqs.reserve(parent_count);
    for (std::uint32_t i = 0u; i < parent_count; ++i) {
        s.parent_event_seqs.push_back(decode_u64_le(p + off));
        off += 8u;
    }
    const std::uint32_t live_count = decode_u32_le(p + off);
    off += 4u;
    if (static_cast<std::size_t>(live_count) > (bytes.size() - off) / 16u) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "E_STUB_LIVES", "EventStub live_ref_count exceeds buffer"});
    }
    s.live_object_ids.reserve(live_count);
    for (std::uint32_t i = 0u; i < live_count; ++i) {
        s.live_object_ids.push_back(decode_stable_id_le(p + off));
        off += 16u;
    }
    if (consumed_out) *consumed_out = off;
    return s;
}

std::vector<std::uint8_t> serialize_event_stub_batch(std::span<const EventStub> stubs) {
    std::vector<std::uint8_t> out;
    out.reserve(4u + stubs.size() * kEventStubBaseWireBytes);
    append_u32_le(out, static_cast<std::uint32_t>(stubs.size()));
    for (const auto& st : stubs) {
        const auto encoded = serialize_event_stub(st);
        out.insert(out.end(), encoded.begin(), encoded.end());
    }
    return out;
}

Result<std::vector<EventStub>> deserialize_event_stub_batch(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 4u) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "E_STUB_BATCH_SHORT", "EventStub batch shorter than 4-byte count"});
    }
    const std::uint32_t count = decode_u32_le(bytes.data());
    std::size_t off = 4u;
    if (static_cast<std::size_t>(count) > (bytes.size() - off) / kEventStubBaseWireBytes) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "E_STUB_BATCH_COUNT", "EventStub batch count exceeds payload bounds"});
    }
    std::vector<EventStub> out;
    out.reserve(count);
    for (std::uint32_t i = 0u; i < count; ++i) {
        std::size_t used = 0u;
        auto parsed = deserialize_event_stub(bytes.subspan(off), &used);
        if (!parsed) return std::unexpected(parsed.error());
        out.push_back(std::move(*parsed));
        off += used;
    }
    if (off != bytes.size()) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "E_STUB_BATCH_TAIL", "EventStub batch has trailing unparsed bytes"});
    }
    return out;
}

bool LockChannel::add_lock(ConstraintLock lock) {
    if (lock.lock_id.is_null() || lock.fact_key.empty() || !utf8_is_well_formed(lock.fact_key) ||
        !utf8_is_well_formed(lock.canonical_value_json)) {
        return false;
    }
    if (find_lock(lock.lock_id) != nullptr) return false;
    locks.push_back(std::move(lock));
    return true;
}

const ConstraintLock* LockChannel::find_lock(StableId lock_id) const noexcept {
    for (const auto& l : locks) {
        if (l.lock_id == lock_id) return &l;
    }
    return nullptr;
}

std::uint64_t TemporalChannel::schedule(WorldTime due_tick, std::uint16_t phase, std::uint16_t priority,
                                        StableId owner_id, std::uint32_t action_id, std::uint64_t ordinal,
                                        std::vector<std::uint8_t> payload) {
    const std::uint64_t seq = next_seq++;
    queue.insert(ScheduledEvent{due_tick, phase, priority, owner_id, action_id, ordinal, seq, std::move(payload)});
    return seq;
}

std::vector<ScheduledEvent> TemporalChannel::pop_due(WorldTime now) {
    std::vector<ScheduledEvent> due;
    while (!queue.empty() && queue.begin()->due_tick.ticks <= now.ticks) {
        due.push_back(*queue.begin());
        queue.erase(queue.begin());
    }
    return due;
}

World::World() = default;
World::World(const World& other) = default;
World::World(World&& other) noexcept = default;
World& World::operator=(const World& other) = default;
World& World::operator=(World&& other) noexcept = default;
World::~World() = default;

World World::create(const Seed128& seed, const config::RuleStack& rules) {
    World w{};
    w.Omega.master_seed = seed;
    w.Omega.world_key = derive_world_key(seed);
    w.Omega.rules = rules;
    w.Omega.rules.master_seed = seed;
    config::recompute_hashes(w.Omega.rules);
    const std::span<const std::uint8_t, 16> seed_scope(seed.data(), 16u);
    w.Omega.world_id =
        derive_stable_id_v3(w.Omega.world_key, "ISLWE/WORLD-ID/v3", 1u, seed_scope, 0ull, &w.id_registry);
    w.Omega.branch_id =
        derive_stable_id_v3(w.Omega.world_key, "ISLWE/BRANCH-ID/v3", 2u, seed_scope, 0ull, &w.id_registry);
    w.Omega.now = WorldTime{0};
    w.Omega.genesis_age = GeologicAgeYears{static_cast<std::int64_t>(w.Omega.rules.identity.history_years)};
    w.Omega.snapshot = WorldSnapshotHeader{0u, 0u, 0u, 0u, w.Omega.now};
    return w;
}

WorldSnapshotHeader World::snapshot_header() const noexcept {
    WorldSnapshotHeader hdr = Omega.snapshot;
    hdr.tick = Omega.now;
    return hdr;
}

std::shared_ptr<tx::FluxBook> World::new_book() const {
    const auto book = std::make_shared<tx::FluxBook>();
    book->world_key = Omega.world_key;
    book->tick = Omega.now.ticks;
    return book;
}

Result<void> World::commit_book(const std::shared_ptr<const tx::FluxBook>& book) {
    if (book->empty()) return {};
    auto committed = flux_gate.commit_book(book);
    if (committed.has_value()) last_book = book;
    return committed;
}

std::vector<std::uint8_t> World::upgx_of_last_batch() const {
    if (!last_book) return last_upgx_batch;
    return tx::serialize_upgx_batch(flux_gate.receipts_of(*last_book)).value_or(std::vector<std::uint8_t>{});
}

std::vector<std::uint8_t> World::upgx_batch_for_save() const {
    const auto since_last_step = flux_gate.committed_receipts_of(Omega.now.ticks);
    if (since_last_step.empty()) return upgx_of_last_batch();
    auto receipts = tx::deserialize_upgx_batch(upgx_of_last_batch()).value_or(std::vector<tx::FluxReceipt>{});
    for (const auto& r : since_last_step)
        if (std::ranges::find(receipts, r.transaction_id, &tx::FluxReceipt::transaction_id) == receipts.end())
            receipts.push_back(r);
    return tx::serialize_upgx_batch(receipts).value_or(upgx_of_last_batch());
}

void World::drop_derivable_caches() {
    Gcal.chunk_cache.clear();
    Phi.chunks.clear();
    Gamma.nodes.clear();
    Gamma.edges.clear();
    // Retain compacted SBK3 bricks whose Dcal delta chains were already drained and hashed (§4.1)
    std::erase_if(V.chunks, [](const auto& kv) { return !kv.second || kv.second->compaction_count() == 0u; });
    L.chunks.clear();
    L.active_geometry_budget = 0u;
    L.active_sim_budget = 0u;
    N.cached_portal_edges = 0;
    M.chunks.clear();
    lists = {};
    Psi.chunks.clear();
    S.chunks.clear();
}

Blake3Hash World::compute_authoritative_hash(HashScope scope) const {
    std::vector<std::uint8_t> buf;
    buf.reserve(4096u + Hcal.chambers.size() * 320u + Hcal.gas_grids.size() * 49200u +
                Hcal.surge_grids.size() * 45100u + Theta.events.size() * 128u + E.entities.size() * 256u);

    // Omega (uses identity_hash + gameplay_hash, NEVER presentation_hash)
    append_stable_id_le(buf, Omega.world_id);
    append_stable_id_le(buf, Omega.branch_id);
    buf.insert(buf.end(), Omega.master_seed.begin(), Omega.master_seed.end());
    buf.insert(buf.end(), Omega.rules.identity_hash.begin(), Omega.rules.identity_hash.end());
    buf.insert(buf.end(), Omega.rules.gameplay_hash.begin(), Omega.rules.gameplay_hash.end());
    append_i64_le(buf, Omega.now.ticks);
    append_u64_le(buf, Omega.snapshot.world_rev);
    append_u64_le(buf, Omega.snapshot.geom_rev);
    append_u64_le(buf, Omega.snapshot.phys_epoch);
    append_u64_le(buf, Omega.snapshot.env_epoch);
    append_u64_le(buf, next_flux_tx_ordinal);

    // Hcal
    append_u64_le(buf, Hcal.chambers.size());
    for (const auto& ch : Hcal.chambers) {
        append_stable_id_le(buf, ch.id);
        append_i64_le(buf, ch.chunk.x);
        append_i64_le(buf, ch.chunk.y);
        append_i64_le(buf, ch.chunk.z);
        append_i64_le(buf, ch.floor_y_mm);
        append_i64_le(buf, ch.ceil_y_mm);
        append_i64_le(buf, ch.water_mL);
        append_i64_le(buf, ch.capacity_mL);
        append_i32_le(buf, ch.pH_q8);
        append_i32_le(buf, ch.temperature_mK);
        append_i32_le(buf, ch.wall_temperature_mK);
        append_i64_le(buf, ch.gas_heat_rem_mJ);
        append_i64_le(buf, ch.wall_heat_rem_mJ);
        append_i32_le(buf, ch.pressure_Pa);
        append_i32_le(buf, ch.silt_turbidity_q16);
        append_i32_le(buf, ch.scent_intensity_q16);
        append_i64_le(buf, ch.scent_source_chunk.x);
        append_i64_le(buf, ch.scent_source_chunk.y);
        append_i64_le(buf, ch.scent_source_chunk.z);
        append_i64_le(buf, ch.dissolved_mass_mg);
        append_i64_le(buf, ch.ice_mass_mg);
        append_i32_le(buf, ch.freeze_thaw_cycles);
        buf.push_back(static_cast<std::uint8_t>((ch.sealed ? 1u : 0u) | (ch.vented ? 2u : 0u) |
                                                (ch.exposes_sulfide ? 4u : 0u) | (ch.exposes_coal ? 8u : 0u) |
                                                (ch.freeze_thaw_was_frozen ? 16u : 0u)));
        for (std::size_t z = 0; z < 3u; ++z) {
            for (std::size_t s = 0; s < 8u; ++s) {
                append_i64_le(buf, ch.gas_umol[z][s]);
            }
        }
    }
    append_u64_le(buf, Hcal.conduits.size());
    for (const auto& cd : Hcal.conduits) {
        append_u32_le(buf, cd.node_a);
        append_u32_le(buf, cd.node_b);
        buf.push_back(static_cast<std::uint8_t>(cd.model));
        append_i64_le(buf, cd.crest_y_mm);
        append_i64_le(buf, cd.conductance);
        append_u16_le(buf, cd.aperture_u16);
        append_i64_le(buf, cd.air_conductance);
        append_i64_le(buf, cd.last_water_flux_mL);
        append_i64_le(buf, cd.last_air_flux_mL);
    }
    append_i64_le(buf, Hcal.barometric_phase_ticks);
    append_i64_le(buf, Hcal.conserved_vapor_sink_mL);
    append_i64_le(buf, Hcal.conserved_co2_sink_g);
    append_u64_le(buf, Hcal.surge_grids.size());
    for (const auto& [cc, sg] : Hcal.surge_grids) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        append_u32_le(buf, sg.target_sump_node);
        buf.push_back(sg.active ? 1u : 0u);
        for (std::size_t i = 0; i < sg.floor_mm.size(); ++i) {
            append_i32_le(buf, sg.floor_mm[i]);
            append_i64_le(buf, sg.water_mL[i]);
            append_i32_le(buf, sg.flux_n_mL[i]);
            append_i32_le(buf, sg.flux_s_mL[i]);
            append_i32_le(buf, sg.flux_e_mL[i]);
            append_i32_le(buf, sg.flux_w_mL[i]);
            append_i64_le(buf, sg.hu_mm2_s[i]);
            append_i64_le(buf, sg.hv_mm2_s[i]);
        }
    }
    append_u64_le(buf, Hcal.gas_grids.size());
    for (const auto& [cc, gg] : Hcal.gas_grids) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        append_u32_le(buf, gg.parent_chamber_idx);
        append_i32_le(buf, gg.draft_vx_mm_s);
        append_i32_le(buf, gg.draft_vz_mm_s);
        buf.push_back(gg.active ? 1u : 0u);
        static_assert(sizeof(gg.gas_umol) == world::SpatialGasGrid::kCellCount * 8u * sizeof(std::int64_t));
        if constexpr (std::endian::native == std::endian::little) {
            const auto* raw = reinterpret_cast<const std::uint8_t*>(gg.gas_umol.data());
            buf.insert(buf.end(), raw, raw + sizeof(gg.gas_umol));
            const auto* raw_q = reinterpret_cast<const std::uint8_t*>(gg.thermal_mJ.data());
            buf.insert(buf.end(), raw_q, raw_q + sizeof(gg.thermal_mJ));
        } else {
            for (const auto& cell : gg.gas_umol) {
                for (std::int64_t m : cell)
                    append_i64_le(buf, m);
            }
            for (std::int64_t q : gg.thermal_mJ)
                append_i64_le(buf, q);
        }
    }

    // Dcal
    append_u64_le(buf, Dcal.sdf_edits.size());
    for (const auto& [cc, edits] : Dcal.sdf_edits) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        append_u64_le(buf, edits.size());
        for (const auto& e : edits) {
            buf.push_back(static_cast<std::uint8_t>(e.kind));
            append_i64_le(buf, e.local_center_mm.x);
            append_i64_le(buf, e.local_center_mm.y);
            append_i64_le(buf, e.local_center_mm.z);
            append_i64_le(buf, e.half_extents_mm.x);
            append_i64_le(buf, e.half_extents_mm.y);
            append_i64_le(buf, e.half_extents_mm.z);
            append_i32_le(buf, e.radius_mm);
            append_u16_le(buf, e.mat_id);
            append_u32_le(buf, e.flags);
            append_i64_le(buf, e.tick);
        }
    }
    append_u64_le(buf, Dcal.sluice_apertures.size());
    for (const auto& [sid, ap] : Dcal.sluice_apertures) {
        append_stable_id_le(buf, sid);
        append_u16_le(buf, ap);
    }
    append_u64_le(buf, Dcal.door_states.size());
    for (const auto& [sid, open] : Dcal.door_states) {
        append_stable_id_le(buf, sid);
        buf.push_back(open ? 1u : 0u);
    }
    append_u64_le(buf, Dcal.chalk_blazes.size());
    for (const auto& cb : Dcal.chalk_blazes) {
        append_stable_id_le(buf, cb.id);
        append_i64_le(buf, cb.chunk.x);
        append_i64_le(buf, cb.chunk.y);
        append_i64_le(buf, cb.chunk.z);
        append_i64_le(buf, cb.local_mm.x);
        append_i64_le(buf, cb.local_mm.y);
        append_i64_le(buf, cb.local_mm.z);
        append_u32_le(buf, static_cast<std::uint32_t>(cb.symbol.size()));
        buf.insert(buf.end(), cb.symbol.begin(), cb.symbol.end());
        append_i64_le(buf, cb.tick);
    }
    append_u64_le(buf, Dcal.guidelines.size());
    for (const auto& gl : Dcal.guidelines) {
        append_stable_id_le(buf, gl.id);
        append_i64_le(buf, gl.start_mm.x);
        append_i64_le(buf, gl.start_mm.y);
        append_i64_le(buf, gl.start_mm.z);
        append_i64_le(buf, gl.end_mm.x);
        append_i64_le(buf, gl.end_mm.y);
        append_i64_le(buf, gl.end_mm.z);
        append_i32_le(buf, gl.length_mm);
    }
    append_u64_le(buf, Dcal.stelae.size());
    for (const auto& st : Dcal.stelae) {
        append_stable_id_le(buf, st.id);
        append_i64_le(buf, st.chunk.x);
        append_i64_le(buf, st.chunk.y);
        append_i64_le(buf, st.chunk.z);
        append_i64_le(buf, st.local_mm.x);
        append_i64_le(buf, st.local_mm.y);
        append_i64_le(buf, st.local_mm.z);
        append_u64_le(buf, st.event_seq);
        append_u32_le(buf, static_cast<std::uint32_t>(st.inscription.size()));
        buf.insert(buf.end(), st.inscription.begin(), st.inscription.end());
    }
    if (!Dcal.shoring_posts.empty()) {
        append_u32_le(buf, 0x54081E01u);
        append_u64_le(buf, Dcal.shoring_posts.size());
        for (const auto& sp : Dcal.shoring_posts) {
            append_stable_id_le(buf, sp.id);
            append_i64_le(buf, sp.chunk.x);
            append_i64_le(buf, sp.chunk.y);
            append_i64_le(buf, sp.chunk.z);
            append_i64_le(buf, sp.base_mm.x);
            append_i64_le(buf, sp.base_mm.y);
            append_i64_le(buf, sp.base_mm.z);
            append_i64_le(buf, sp.ceil_y_mm);
        }
    }
    {
        std::size_t compacted_chunks = 0u;
        for (const auto& [cc, vol] : V.chunks) {
            (void)cc;
            if (vol && vol->compaction_count() > 0u) ++compacted_chunks;
        }
        if (compacted_chunks > 0u) {
            append_u32_le(buf, 0x53424B33u); // "SBK3"
            append_u64_le(buf, compacted_chunks);
            for (const auto& [cc, vol] : V.chunks) {
                if (!vol || vol->compaction_count() == 0u) continue;
                append_i64_le(buf, cc.x);
                append_i64_le(buf, cc.y);
                append_i64_le(buf, cc.z);
                const Blake3Hash bh = vol->compute_compacted_hash();
                buf.insert(buf.end(), bh.begin(), bh.end());
            }
        }
    }

    // A (Anchors)
    append_u64_le(buf, A.anchors.size());
    for (const auto& a : A.anchors) {
        append_stable_id_le(buf, a.id);
        append_u32_le(buf, static_cast<std::uint32_t>(a.kind.size()));
        buf.insert(buf.end(), a.kind.begin(), a.kind.end());
        append_i64_le(buf, a.bounds.min.x);
        append_i64_le(buf, a.bounds.min.y);
        append_i64_le(buf, a.bounds.min.z);
        append_i64_le(buf, a.bounds.max.x);
        append_i64_le(buf, a.bounds.max.y);
        append_i64_le(buf, a.bounds.max.z);
        append_u32_le(buf, a.priority);
    }

    // E (Entities)
    append_u64_le(buf, E.entities.size());
    for (const auto& e : E.entities) {
        append_stable_id_le(buf, e.id);
        buf.push_back(static_cast<std::uint8_t>(e.kind));
        append_u32_le(buf, static_cast<std::uint32_t>(e.tag.size()));
        buf.insert(buf.end(), e.tag.begin(), e.tag.end());
        append_i64_le(buf, e.pos.x_mm);
        append_i64_le(buf, e.pos.y_mm);
        append_i64_le(buf, e.pos.z_mm);
        append_i64_le(buf, e.vel_mm_s.x);
        append_i64_le(buf, e.vel_mm_s.y);
        append_i64_le(buf, e.vel_mm_s.z);
        append_i32_le(buf, e.yaw_mdeg);
        append_i32_le(buf, e.pitch_mdeg);
        buf.push_back(e.posture);
        append_i32_le(buf, e.health_hp);
        append_i32_le(buf, e.stamina_ticks);
        append_i32_le(buf, e.pulmonary_o2_ticks);
        buf.push_back(static_cast<std::uint8_t>((e.lantern_lit ? 1u : 0u) | (e.safety_lamp_intact ? 2u : 0u)));
        append_stable_id_le(buf, e.faction_id);
        for (std::int64_t u : e.inventory_units)
            append_i64_le(buf, u);
        append_i64_le(buf, e.credits);
    }
    if (const Population kept = scope == HashScope::Everything ? E.population.stored() : Population{}; !kept.empty()) {
        const Blake3Hash population = hash_population(kept);
        buf.insert(buf.end(), population.begin(), population.end());
    }

    // Theta (History + Artifact Custody)
    append_u64_le(buf, Theta.next_seq);
    append_u64_le(buf, Theta.events.size());
    for (const auto& ev : Theta.events) {
        append_u64_le(buf, ev.sequence);
        append_i64_le(buf, ev.timestamp.ticks);
        buf.push_back(static_cast<std::uint8_t>(ev.type));
        append_stable_id_le(buf, ev.actor_id);
        append_stable_id_le(buf, ev.target_id);
        append_i64_le(buf, ev.location_chunk.x);
        append_i64_le(buf, ev.location_chunk.y);
        append_i64_le(buf, ev.location_chunk.z);
        append_i64_le(buf, ev.location_mm.x);
        append_i64_le(buf, ev.location_mm.y);
        append_i64_le(buf, ev.location_mm.z);
        append_u32_le(buf, static_cast<std::uint32_t>(ev.summary.size()));
        buf.insert(buf.end(), ev.summary.begin(), ev.summary.end());
    }
    append_u64_le(buf, Theta.artifacts.size());
    for (const auto& art : Theta.artifacts) {
        append_stable_id_le(buf, art.artifact_id);
        append_u32_le(buf, static_cast<std::uint32_t>(art.name.size()));
        buf.insert(buf.end(), art.name.begin(), art.name.end());
        append_i64_le(buf, art.forged_at.ticks);
        append_stable_id_le(buf, art.current_custodian);
        append_i64_le(buf, art.current_chunk.x);
        append_i64_le(buf, art.current_chunk.y);
        append_i64_le(buf, art.current_chunk.z);
        append_i64_le(buf, art.current_pos_mm.x);
        append_i64_le(buf, art.current_pos_mm.y);
        append_i64_le(buf, art.current_pos_mm.z);
        append_u64_le(buf, art.event_chain.size());
        for (std::uint64_t seq : art.event_chain)
            append_u64_le(buf, seq);
    }
    append_u64_le(buf, Theta.event_stubs.size());
    for (const auto& stub : Theta.event_stubs) {
        const auto encoded = serialize_event_stub(stub);
        buf.insert(buf.end(), encoded.begin(), encoded.end());
    }
    append_u64_le(buf, Theta.frontier_contracts.size());
    for (const auto& fc : Theta.frontier_contracts) {
        append_stable_id_le(buf, fc.contract_id);
        append_i64_le(buf, fc.source_region.x);
        append_i64_le(buf, fc.source_region.y);
        append_i64_le(buf, fc.source_region.z);
        append_i64_le(buf, fc.target_region.x);
        append_i64_le(buf, fc.target_region.y);
        append_i64_le(buf, fc.target_region.z);
        append_i64_le(buf, fc.committed_at.ticks);
        append_u16_le(buf, static_cast<std::uint16_t>(fc.kind));
        append_stable_id_le(buf, fc.subject_id);
        buf.insert(buf.end(), fc.constraint_hash.begin(), fc.constraint_hash.end());
        buf.push_back(fc.fulfilled ? 1u : 0u);
    }

    // H (Constraint & Designer/Quest Locks — Authoritative)
    append_u64_le(buf, H.locks.size());
    for (const auto& lk : H.locks) {
        append_stable_id_le(buf, lk.lock_id);
        append_stable_id_le(buf, lk.scope_id);
        buf.push_back(static_cast<std::uint8_t>(lk.strength));
        append_u32_le(buf, static_cast<std::uint32_t>(lk.fact_key.size()));
        buf.insert(buf.end(), lk.fact_key.begin(), lk.fact_key.end());
        append_u32_le(buf, static_cast<std::uint32_t>(lk.canonical_value_json.size()));
        buf.insert(buf.end(), lk.canonical_value_json.begin(), lk.canonical_value_json.end());
        append_i64_le(buf, lk.created_at.ticks);
    }

    // T (Temporal Scheduled Event Queue — Authoritative)
    append_u64_le(buf, T.next_seq);
    append_u64_le(buf, T.queue.size());
    for (const auto& ev : T.queue) {
        append_i64_le(buf, ev.due_tick.ticks);
        append_u16_le(buf, ev.phase);
        append_u16_le(buf, ev.priority);
        append_stable_id_le(buf, ev.owner_id);
        append_u32_le(buf, ev.action_id);
        append_u64_le(buf, ev.ordinal);
        append_u64_le(buf, ev.seq);
        append_u32_le(buf, static_cast<std::uint32_t>(ev.payload.size()));
        buf.insert(buf.end(), ev.payload.begin(), ev.payload.end());
    }

    // Kappa
    append_u64_le(buf, Kappa.agent_knowledge.size());
    for (const auto& [aid, ak] : Kappa.agent_knowledge) {
        append_stable_id_le(buf, aid);
        append_u64_le(buf, ak.beliefs.size());
        for (const auto& bl : ak.beliefs) {
            append_stable_id_le(buf, bl.subject_id);
            append_i64_le(buf, bl.believed_chunk.x);
            append_i64_le(buf, bl.believed_chunk.y);
            append_i64_le(buf, bl.believed_chunk.z);
            append_u32_le(buf, static_cast<std::uint32_t>(bl.claim.size()));
            buf.insert(buf.end(), bl.claim.begin(), bl.claim.end());
            append_i32_le(buf, bl.confidence_q16);
            append_i64_le(buf, bl.last_updated.ticks);
            buf.push_back(bl.stale_or_distorted ? 1u : 0u);
        }
        append_u64_le(buf, ak.maps.size());
        for (const auto& mp : ak.maps) {
            append_stable_id_le(buf, mp.map_id);
            append_stable_id_le(buf, mp.author_id);
            append_i64_le(buf, mp.authored_at.ticks);
            append_u64_le(buf, mp.known_chunks.size());
            for (const auto& kc : mp.known_chunks) {
                append_i64_le(buf, kc.x);
                append_i64_le(buf, kc.y);
                append_i64_le(buf, kc.z);
            }
            append_u64_le(buf, mp.annotations.size());
            for (const auto& ann : mp.annotations) {
                append_u32_le(buf, static_cast<std::uint32_t>(ann.size()));
                buf.insert(buf.end(), ann.begin(), ann.end());
            }
            buf.push_back(mp.contains_outdated_drift ? 1u : 0u);
        }
        append_u64_le(buf, ak.visited_chunks.size());
        for (const auto& vc : ak.visited_chunks) {
            append_i64_le(buf, vc.x);
            append_i64_le(buf, vc.y);
            append_i64_le(buf, vc.z);
        }
    }
    append_u64_le(buf, Kappa.faction_knowledge.size());
    for (const auto& [fid, fk] : Kappa.faction_knowledge) {
        append_stable_id_le(buf, fid);
        append_u64_le(buf, fk.beliefs.size());
        for (const auto& bl : fk.beliefs) {
            append_stable_id_le(buf, bl.subject_id);
            append_i64_le(buf, bl.believed_chunk.x);
            append_i64_le(buf, bl.believed_chunk.y);
            append_i64_le(buf, bl.believed_chunk.z);
            append_u32_le(buf, static_cast<std::uint32_t>(bl.claim.size()));
            buf.insert(buf.end(), bl.claim.begin(), bl.claim.end());
            append_i32_le(buf, bl.confidence_q16);
            append_i64_le(buf, bl.last_updated.ticks);
            buf.push_back(bl.stale_or_distorted ? 1u : 0u);
        }
        append_u64_le(buf, fk.visited_chunks.size());
        for (const auto& vc : fk.visited_chunks) {
            append_i64_le(buf, vc.x);
            append_i64_le(buf, vc.y);
            append_i64_le(buf, vc.z);
        }
    }
    append_u64_le(buf, Kappa.in_flight_rumors.size());
    for (const auto& rm : Kappa.in_flight_rumors) {
        append_stable_id_le(buf, rm.origin_agent);
        append_stable_id_le(buf, rm.origin_faction);
        append_stable_id_le(buf, rm.target_faction);
        append_u32_le(buf, static_cast<std::uint32_t>(rm.claim.size()));
        buf.insert(buf.end(), rm.claim.begin(), rm.claim.end());
        append_i64_le(buf, rm.chunk.x);
        append_i64_le(buf, rm.chunk.y);
        append_i64_le(buf, rm.chunk.z);
        append_i64_le(buf, rm.target_chunk.x);
        append_i64_le(buf, rm.target_chunk.y);
        append_i64_le(buf, rm.target_chunk.z);
        append_i32_le(buf, rm.hops);
        append_i64_le(buf, rm.transit_ticks_remaining);
        append_i32_le(buf, rm.confidence_q16);
        append_i64_le(buf, rm.emitted_at.ticks);
    }

    // Lambda
    append_u64_le(buf, Lambda.regions.size());
    for (const auto& [cc, reg] : Lambda.regions) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        append_i64_le(buf, reg.e_sulfide_iron);
        append_i64_le(buf, reg.e_serpentinization_h2);
        append_i64_le(buf, reg.e_radiolysis);
        append_i64_le(buf, reg.e_detritus);
        for (std::int64_t b : reg.biomass_mg)
            append_i64_le(buf, b);
        append_i64_le(buf, reg.cumulative_geochem_input_mg);
        append_i64_le(buf, reg.detritus_respiration_sink_mg);
        append_i64_le(buf, reg.mycelial_vibration_tick);
        append_i64_le(buf, reg.mycelial_vibration_src.x);
        append_i64_le(buf, reg.mycelial_vibration_src.y);
        append_i64_le(buf, reg.mycelial_vibration_src.z);
    }

    // Xi
    append_u64_le(buf, Xi.holds.size());
    for (const auto& h : Xi.holds) {
        append_stable_id_le(buf, h.hold_id);
        append_i64_le(buf, h.chunk.x);
        append_i64_le(buf, h.chunk.y);
        append_i64_le(buf, h.chunk.z);
        append_u32_le(buf, static_cast<std::uint32_t>(h.name.size()));
        buf.insert(buf.end(), h.name.begin(), h.name.end());
        append_i64_le(buf, h.credits);
        for (std::int64_t u : h.goods_units)
            append_i64_le(buf, u);
    }
    append_u64_le(buf, Xi.caravans.size());
    for (const auto& cv : Xi.caravans) {
        append_stable_id_le(buf, cv.caravan_id);
        append_stable_id_le(buf, cv.from_hold);
        append_stable_id_le(buf, cv.to_hold);
        buf.push_back(cv.good_id);
        append_i64_le(buf, cv.units);
        append_i64_le(buf, cv.remaining_ticks);
        append_i64_le(buf, cv.current_chunk.x);
        append_i64_le(buf, cv.current_chunk.y);
        append_i64_le(buf, cv.current_chunk.z);
        append_u64_le(buf, cv.route.size());
        for (const auto& rc : cv.route) {
            append_i64_le(buf, rc.x);
            append_i64_le(buf, rc.y);
            append_i64_le(buf, rc.z);
        }
        append_u64_le(buf, cv.route_index);
        buf.push_back(cv.returning ? 1u : 0u);
    }
    append_u64_le(buf, Xi.active_jobs.size());
    for (const auto& jb : Xi.active_jobs) {
        append_stable_id_le(buf, jb.job_id);
        append_u64_le(buf, jb.hold_index);
        buf.push_back(jb.recipe_id);
        append_i64_le(buf, jb.remaining_ticks);
        append_i64_le(buf, jb.committed_input_mass_g);
    }
    append_i64_le(buf, Xi.total_crafted_recipes);

    // Sigma
    append_u64_le(buf, Sigma.factions.size());
    for (const auto& f : Sigma.factions) {
        append_stable_id_le(buf, f.id);
        append_u32_le(buf, static_cast<std::uint32_t>(f.name.size()));
        buf.insert(buf.end(), f.name.begin(), f.name.end());
        buf.push_back(static_cast<std::uint8_t>(f.culture));
        append_stable_id_le(buf, f.home_hold);
        append_i32_le(buf, f.relation_to_player);
    }
    append_u64_le(buf, Sigma.expeditions.size());
    for (const auto& ex : Sigma.expeditions) {
        append_stable_id_le(buf, ex.charter_id);
        append_stable_id_le(buf, ex.hold_id);
        append_u64_le(buf, ex.members.size());
        for (const auto& mem : ex.members)
            append_stable_id_le(buf, mem);
        append_u64_le(buf, ex.filed_route.size());
        for (const auto& rc : ex.filed_route) {
            append_i64_le(buf, rc.x);
            append_i64_le(buf, rc.y);
            append_i64_le(buf, rc.z);
        }
        append_i64_le(buf, ex.departed_at.ticks);
        append_i64_le(buf, ex.expected_return.ticks);
        append_i64_le(buf, ex.grace_ticks);
        buf.push_back(static_cast<std::uint8_t>((ex.trapped ? 1u : 0u) | (ex.returned ? 2u : 0u) |
                                                (ex.rescue_dispatched ? 4u : 0u)));
        append_stable_id_le(buf, ex.rescue_charter_id);
    }

    // Rho
    append_u64_le(buf, Rho.spans.size());
    for (const auto& sp : Rho.spans) {
        append_stable_id_le(buf, sp.id);
        append_i64_le(buf, sp.chunk.x);
        append_i64_le(buf, sp.chunk.y);
        append_i64_le(buf, sp.chunk.z);
        append_i64_le(buf, sp.center_mm.x);
        append_i64_le(buf, sp.center_mm.y);
        append_i64_le(buf, sp.center_mm.z);
        buf.push_back(sp.rock_unit_id);
        append_i32_le(buf, sp.gsi);
        append_i32_le(buf, sp.sigma_ci_mpa);
        append_i32_le(buf, sp.density_kg_m3);
        append_i32_le(buf, sp.span_mm);
        append_i32_le(buf, sp.arch_thickness_mm);
        append_i32_le(buf, sp.shoring_support_mm);
        append_i32_le(buf, sp.depth_m);
        append_i64_le(buf, sp.safety_factor_q16);
        buf.push_back(static_cast<std::uint8_t>((sp.collapsed ? 1u : 0u) | (sp.precursor_pop_emitted ? 2u : 0u) |
                                                (sp.rockburst_triggered ? 4u : 0u) |
                                                (sp.pore_water_saturated ? 8u : 0u)));
        append_i32_le(buf, sp.iron_corrosion_u16);
        append_i32_le(buf, sp.principal_stress_s1_q16);
        append_i32_le(buf, sp.principal_stress_s2_q16);
        append_i32_le(buf, sp.principal_stress_s3_q16);
        append_i32_le(buf, sp.principal_stress_azimuth_q16);
        append_i32_le(buf, sp.span_azimuth_q16);
        append_i32_le(buf, sp.column_support_mm);
    }
    append_u64_le(buf, Rho.fires.size());
    for (const auto& fi : Rho.fires) {
        append_stable_id_le(buf, fi.id);
        append_u32_le(buf, fi.chamber_index);
        buf.push_back(fi.gas_zone);
        append_i64_le(buf, fi.fuel_g);
        append_i32_le(buf, fi.temperature_mK);
        buf.push_back(static_cast<std::uint8_t>((fi.shielded_safety_lamp ? 1u : 0u) | (fi.active ? 2u : 0u)));
    }
    append_u64_le(buf, Rho.fault_strains.size());
    for (const auto& fs : Rho.fault_strains) {
        append_stable_id_le(buf, fs.fault_id);
        append_i64_le(buf, fs.chunk.x);
        append_i64_le(buf, fs.chunk.y);
        append_i64_le(buf, fs.chunk.z);
        append_i64_le(buf, fs.accumulated_strain_q16);
        append_i64_le(buf, fs.threshold_q16);
        append_i64_le(buf, fs.last_tremor_tick);
    }
    append_u64_le(buf, Rho.last_tick_accepted_proposals);
    append_u64_le(buf, Rho.last_tick_rejected_proposals);
    if (!Rho.pending_collapses.empty()) {
        append_u32_le(buf, 0x50434F4Cu); // "PCOL" (omitted when empty to preserve pre-5E golden hashes)
        append_u64_le(buf, Rho.pending_collapses.size());
        for (const auto& pc : Rho.pending_collapses) {
            append_stable_id_le(buf, pc.collapse_id);
            append_i64_le(buf, pc.chunk.x);
            append_i64_le(buf, pc.chunk.y);
            append_i64_le(buf, pc.chunk.z);
            append_i64_le(buf, pc.detached_slab_mm.min.x);
            append_i64_le(buf, pc.detached_slab_mm.min.y);
            append_i64_le(buf, pc.detached_slab_mm.min.z);
            append_i64_le(buf, pc.detached_slab_mm.max.x);
            append_i64_le(buf, pc.detached_slab_mm.max.y);
            append_i64_le(buf, pc.detached_slab_mm.max.z);
            append_i64_le(buf, pc.floor_target_mm.x);
            append_i64_le(buf, pc.floor_target_mm.y);
            append_i64_le(buf, pc.floor_target_mm.z);
            append_i64_le(buf, pc.breakout_local_mm.x);
            append_i64_le(buf, pc.breakout_local_mm.y);
            append_i64_le(buf, pc.breakout_local_mm.z);
            append_i32_le(buf, pc.breakout_radius_mm);
            append_i32_le(buf, pc.density_kg_m3);
            append_u32_le(buf, pc.requested_shards);
            append_i64_le(buf, pc.spawn_tick);
            buf.push_back(pc.is_rockburst ? 1u : 0u);
        }
    }

    // Rcal
    append_u64_le(buf, Rcal.regions.size());
    for (const auto& [cc, rr] : Rcal.regions) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        buf.push_back(static_cast<std::uint8_t>(rr.tier));
        append_i64_le(buf, rr.stock_water_mL);
        append_i64_le(buf, rr.stock_biomass_mg);
        append_i64_le(buf, rr.stock_goods_g);
        append_i64_le(buf, rr.stock_credits);
        append_u32_le(buf, rr.artifact_count);
    }

    return blake3_hash(buf);
}

JsonValue World::summarize_canonical() const {
    JsonValue j = JsonValue::object();
    j["world_id_hi"] = static_cast<std::int64_t>(Omega.world_id.hi);
    j["world_id_lo"] = static_cast<std::int64_t>(Omega.world_id.lo);
    j["tick"] = Omega.now.ticks;
    j["identity_hash"] = hex_encode(Omega.rules.identity_hash);
    j["gameplay_hash"] = hex_encode(Omega.rules.gameplay_hash);
    j["authoritative_hash"] = hex_encode(compute_authoritative_hash());
    j["hydro_chambers"] = static_cast<std::int64_t>(Hcal.chambers.size());
    j["entities"] = static_cast<std::int64_t>(E.entities.size());
    j["history_events"] = static_cast<std::int64_t>(Theta.events.size());
    j["artifacts"] = static_cast<std::int64_t>(Theta.artifacts.size());
    j["holds"] = static_cast<std::int64_t>(Xi.holds.size());
    j["factions"] = static_cast<std::int64_t>(Sigma.factions.size());
    j["spans"] = static_cast<std::int64_t>(Rho.spans.size());
    j["ecology_regions"] = static_cast<std::int64_t>(Lambda.regions.size());
    return j;
}

} // namespace islwe::world
