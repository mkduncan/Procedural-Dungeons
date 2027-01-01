#include "islwe/world/flux_ledger.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <utility>

namespace islwe::tx {

namespace {

struct StockGroupKey {
    ConservedQuantity quantity{ConservedQuantity::MassMg};
    std::uint32_t subtype_id{0};

    friend bool operator<(const StockGroupKey& a, const StockGroupKey& b) noexcept {
        const auto qa = static_cast<std::uint16_t>(a.quantity);
        const auto qb = static_cast<std::uint16_t>(b.quantity);
        return std::tie(qa, a.subtype_id) < std::tie(qb, b.subtype_id);
    }
};

} // namespace

std::array<std::uint8_t, kFluxReceiptWireBytes> serialize_flux_receipt(const FluxReceipt& r) noexcept {
    std::array<std::uint8_t, kFluxReceiptWireBytes> out{};
    std::uint8_t* p = out.data();
    encode_stable_id_le(p + 0u, r.transaction_id);
    encode_stable_id_le(p + 16u, r.interface_id);
    encode_stable_id_le(p + 32u, r.from_owner);
    encode_stable_id_le(p + 48u, r.to_owner);
    encode_i64_le(p + 64u, r.tick);
    encode_u16_le(p + 72u, static_cast<std::uint16_t>(r.quantity));
    encode_u32_le(p + 74u, r.subtype_id);
    encode_i64_le(p + 78u, r.amount);
    return out;
}

Result<FluxReceipt> deserialize_flux_receipt(std::span<const std::uint8_t> bytes) {
    if (bytes.size() != kFluxReceiptWireBytes) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "E_FLUX_RECEIPT_SIZE", "FluxReceipt wire frame must be exactly 86 bytes"});
    }
    const std::uint8_t* p = bytes.data();
    FluxReceipt r{};
    r.transaction_id = decode_stable_id_le(p + 0u);
    r.interface_id = decode_stable_id_le(p + 16u);
    r.from_owner = decode_stable_id_le(p + 32u);
    r.to_owner = decode_stable_id_le(p + 48u);
    r.tick = decode_i64_le(p + 64u);
    r.quantity = static_cast<ConservedQuantity>(decode_u16_le(p + 72u));
    r.subtype_id = decode_u32_le(p + 74u);
    r.amount = decode_i64_le(p + 78u);
    if (!is_valid_conserved_quantity(r.quantity)) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_FLUX_QUANTITY", "Invalid ConservedQuantity in FluxReceipt"});
    }
    if (r.amount < 0LL) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_FLUX_NEG_AMOUNT", "FluxReceipt amount must be non-negative"});
    }
    if (r.from_owner.is_null() && r.to_owner.is_null()) {
        return std::unexpected(Error{FailureKind::InputValidation, "E_FLUX_BOTH_NULL",
                                     "FluxReceipt cannot have both from_owner and to_owner null"});
    }
    return r;
}

Result<std::vector<std::uint8_t>> serialize_upgx_batch(std::span<const FluxReceipt> receipts) {
    for (const auto& r : receipts) {
        if (!is_valid_conserved_quantity(r.quantity) || r.amount < 0LL ||
            (r.from_owner.is_null() && r.to_owner.is_null())) {
            return std::unexpected(Error{FailureKind::InputValidation, "E_UPGX_INVALID_RECEIPT",
                                         "Invalid ConservedQuantity, negative amount, or both-null owners in UPGX"});
        }
    }

    const std::size_t payload_size = 8u + receipts.size() * kFluxReceiptWireBytes;
    const std::uint64_t receipt_count = static_cast<std::uint64_t>(receipts.size());
    const std::uint64_t payload_bytes = static_cast<std::uint64_t>(payload_size);

    std::vector<std::uint8_t> out(kUpgxHeaderBytes + payload_size);
    std::uint8_t* const hdr = out.data();
    std::uint8_t* const pay = hdr + kUpgxHeaderBytes;
    encode_u64_le(pay, receipt_count);
    std::uint8_t* dst = pay + 8u;
    for (const auto& r : receipts) {
        encode_stable_id_le(dst + 0u, r.transaction_id);
        encode_stable_id_le(dst + 16u, r.interface_id);
        encode_stable_id_le(dst + 32u, r.from_owner);
        encode_stable_id_le(dst + 48u, r.to_owner);
        encode_i64_le(dst + 64u, r.tick);
        encode_u16_le(dst + 72u, static_cast<std::uint16_t>(r.quantity));
        encode_u32_le(dst + 74u, r.subtype_id);
        encode_i64_le(dst + 78u, r.amount);
        dst += kFluxReceiptWireBytes;
    }

    const Blake3Hash payload_hash = blake3_hash(std::span<const std::uint8_t>(pay, payload_size));
    encode_u32_le(hdr + 0x00u, kUpgxMagic);
    encode_u16_le(hdr + 0x04u, kUpgxMajor);
    encode_u16_le(hdr + 0x06u, kUpgxMinor);
    encode_u32_le(hdr + 0x08u, kUpgxKindReceiptBatch);
    encode_u32_le(hdr + 0x0Cu, 0u); // flags MUST be 0
    encode_u64_le(hdr + 0x10u, payload_bytes);
    std::copy_n(payload_hash.data(), payload_hash.size(), hdr + 0x18u);
    return out;
}

Result<std::vector<FluxReceipt>> deserialize_upgx_batch(std::span<const std::uint8_t> bytes,
                                                        std::size_t max_raw_bytes) {
    if (bytes.size() < kUpgxHeaderBytes + 8u) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "E_UPGX_SHORT", "UPGX buffer shorter than 56B header + 8B count"});
    }
    const std::uint8_t* p = bytes.data();
    const std::uint32_t magic = decode_u32_le(p + 0x00u);
    const std::uint16_t major = decode_u16_le(p + 0x04u);
    const std::uint16_t minor = decode_u16_le(p + 0x06u);
    const std::uint32_t kind = decode_u32_le(p + 0x08u);
    const std::uint32_t flags = decode_u32_le(p + 0x0Cu);
    const std::uint64_t payload_bytes = decode_u64_le(p + 0x10u);

    if (magic != kUpgxMagic) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "E_UPGX_MAGIC", "Invalid UPGX magic"});
    }
    if (major != kUpgxMajor || minor != kUpgxMinor || kind != kUpgxKindReceiptBatch) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "E_UPGX_VERSION", "Unsupported UPGX version or record_kind"});
    }
    if (flags != 0u) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_UPGX_FLAGS", "Nonzero UPGX flags must be rejected"});
    }
    if (payload_bytes < 8u || payload_bytes > static_cast<std::uint64_t>(max_raw_bytes)) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "E_UPGX_PAYLOAD_BOUND", "UPGX payload_bytes exceeds ParserLimits"});
    }
    if (bytes.size() - kUpgxHeaderBytes != static_cast<std::size_t>(payload_bytes)) {
        return std::unexpected(
            Error{FailureKind::ParserBound, "E_UPGX_SIZE_MISMATCH", "UPGX buffer size does not match payload_bytes"});
    }

    Blake3Hash expected_hash{};
    std::copy_n(p + 0x18u, 32u, expected_hash.begin());
    const std::span<const std::uint8_t> payload = bytes.subspan(kUpgxHeaderBytes);
    if (blake3_hash(payload) != expected_hash) {
        return std::unexpected(
            Error{FailureKind::ChecksumMismatch, "E_UPGX_HASH", "UPGX payload BLAKE3 checksum mismatch"});
    }

    const std::uint64_t receipt_count = decode_u64_le(payload.data());
    const std::uint64_t avail_receipt_bytes = payload_bytes - 8u;
    if (receipt_count > avail_receipt_bytes / kFluxReceiptWireBytes ||
        receipt_count * static_cast<std::uint64_t>(kFluxReceiptWireBytes) != avail_receipt_bytes) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "E_UPGX_COUNT_MISMATCH",
                                     "UPGX receipt_count inconsistent with payload_bytes"});
    }

    std::vector<FluxReceipt> out;
    out.reserve(static_cast<std::size_t>(receipt_count));
    for (std::uint64_t i = 0u; i < receipt_count; ++i) {
        const std::size_t off = 8u + static_cast<std::size_t>(i) * kFluxReceiptWireBytes;
        auto rec = deserialize_flux_receipt(payload.subspan(off, kFluxReceiptWireBytes));
        if (!rec) return std::unexpected(rec.error());
        out.push_back(*rec);
    }
    return out;
}

Result<void> ConservationGate::set_balance(StableId owner, ConservedQuantity quantity, std::uint32_t subtype_id,
                                           std::int64_t amount) {
    if (owner.is_null()) {
        return std::unexpected(Error{FailureKind::InputValidation, "E_GATE_NULL_OWNER",
                                     "Null owner cannot hold a ConservationGate balance"});
    }
    if (!is_valid_conserved_quantity(quantity)) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_GATE_BAD_QTY", "Invalid ConservedQuantity in set_balance"});
    }
    if (amount < 0LL) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_GATE_NEG_SET", "Negative balance rejected by ConservationGate"});
    }
    balances_[BalanceKey{owner, quantity, subtype_id}] = amount;
    return {};
}

bool ConservationGate::has_balance(StableId owner, ConservedQuantity quantity,
                                   std::uint32_t subtype_id) const noexcept {
    return balances_.find(BalanceKey{owner, quantity, subtype_id}) != balances_.end();
}

std::int64_t ConservationGate::balance(StableId owner, ConservedQuantity quantity,
                                       std::uint32_t subtype_id) const noexcept {
    const auto it = balances_.find(BalanceKey{owner, quantity, subtype_id});
    return (it != balances_.end()) ? it->second : 0LL;
}

Result<void> ConservationGate::commit_batch(std::span<const FluxReceipt> receipts, std::uint64_t expected_revision,
                                            std::uint32_t flags) {
    if (flags != 0u) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_GATE_FLAGS", "Nonzero commit flags rejected without mutation"});
    }
    if (expected_revision != revision_) {
        return std::unexpected(
            Error{FailureKind::StaleSnapshot, "E_GATE_STALE_REV", "Stale expected_revision rejected without mutation"});
    }

    if (receipts.empty()) {
        ++revision_;
        return {};
    }

    // Validate receipt fields & detect duplicates (against the known ids and within batch) without tree/heap allocs.
    constexpr std::size_t kFlatCap = 128u;
    const bool use_flat = receipts.size() <= kFlatCap;
    std::array<StableId, kFlatCap> flat_tx_buf;
    std::vector<StableId> heap_tx_buf;
    StableId* tx_ptr = flat_tx_buf.data();
    if (!use_flat) {
        heap_tx_buf.resize(receipts.size());
        tx_ptr = heap_tx_buf.data();
    }
    const std::size_t n_receipts = receipts.size();
    for (std::size_t i = 0; i < n_receipts; ++i) {
        const auto& r = receipts[i];
        if (r.transaction_id.is_null() || !is_valid_conserved_quantity(r.quantity) || r.amount < 0LL ||
            (r.from_owner.is_null() && r.to_owner.is_null())) {
            return std::unexpected(
                Error{FailureKind::InputValidation, "E_GATE_BAD_RECEIPT", "Invalid FluxReceipt fields"});
        }
        if (r.tick < before_.from_tick) {
            return std::unexpected(Error{FailureKind::InputValidation, "E_GATE_OLD_TX",
                                         "FluxReceipt is older than the receipts that the gate knows"});
        }
        if (latest_.ids.contains(r.transaction_id) || before_.ids.contains(r.transaction_id)) {
            return std::unexpected(
                Error{FailureKind::InputValidation, "E_GATE_DUP_TX", "Duplicate FluxReceipt transaction_id"});
        }
        tx_ptr[i] = r.transaction_id;
    }
    std::sort(tx_ptr, tx_ptr + n_receipts);
    if (std::adjacent_find(tx_ptr, tx_ptr + n_receipts) != tx_ptr + n_receipts) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_GATE_DUP_TX", "Duplicate FluxReceipt transaction_id"});
    }

    struct GroupBalanceDelta {
        StockGroupKey key{};
        WideInt128 ext_source{};
        WideInt128 ext_sink{};
        WideInt128 net_delta{};
    };
    struct StagedEntry {
        BalanceKey key{};
        std::map<BalanceKey, std::int64_t>::iterator it;
        std::int64_t init_val{0};
        std::int64_t cur_val{0};
    };

    std::array<StagedEntry, kFlatCap * 2u> flat_staged;
    std::size_t flat_staged_n = 0u;
    std::array<GroupBalanceDelta, kFlatCap> flat_groups;
    std::size_t flat_groups_n = 0u;
    std::map<BalanceKey, std::pair<std::int64_t, std::int64_t>> map_staged;
    std::map<StockGroupKey, std::array<WideInt128, 3>> map_groups;

    auto get_staged = [&](const BalanceKey& k) -> std::int64_t& {
        if (use_flat) {
            for (std::size_t i = 0; i < flat_staged_n; ++i) {
                if (flat_staged[i].key == k) return flat_staged[i].cur_val;
            }
            const auto it = balances_.find(k);
            const std::int64_t init_v = (it != balances_.end()) ? it->second : 0LL;
            flat_staged[flat_staged_n] = StagedEntry{k, it, init_v, init_v};
            return flat_staged[flat_staged_n++].cur_val;
        }
        auto [it, inserted] = map_staged.emplace(k, std::pair<std::int64_t, std::int64_t>{0LL, 0LL});
        if (inserted) {
            const auto bit = balances_.find(k);
            const std::int64_t init_v = (bit != balances_.end()) ? bit->second : 0LL;
            it->second = {init_v, init_v};
        }
        return it->second.second;
    };

    auto add_ext = [&](const StockGroupKey& grp, WideInt128 amt, bool is_source) {
        if (use_flat) {
            for (std::size_t i = 0; i < flat_groups_n; ++i) {
                auto& g = flat_groups[i];
                if (g.key.quantity == grp.quantity && g.key.subtype_id == grp.subtype_id) {
                    if (is_source) {
                        g.ext_source = wide_add(g.ext_source, amt);
                    } else {
                        g.ext_sink = wide_add(g.ext_sink, amt);
                    }
                    return;
                }
            }
            GroupBalanceDelta g{grp, {}, {}, {}};
            if (is_source) {
                g.ext_source = amt;
            } else {
                g.ext_sink = amt;
            }
            flat_groups[flat_groups_n++] = g;
            return;
        }
        auto& arr = map_groups[grp];
        if (is_source) {
            arr[0] = wide_add(arr[0], amt);
        } else {
            arr[1] = wide_add(arr[1], amt);
        }
    };

    for (const auto& r : receipts) {
        const StockGroupKey grp{r.quantity, r.subtype_id};
        if (!r.from_owner.is_null()) {
            const BalanceKey fk{r.from_owner, r.quantity, r.subtype_id};
            std::int64_t& cur = get_staged(fk);
            if (cur < r.amount) {
                return std::unexpected(Error{FailureKind::UnsatisfiableConstraint, "E_GATE_NEG_BAL",
                                             "Donor balance insufficient for FluxReceipt debit"});
            }
            std::int64_t next = 0LL;
            if (!checked_sub_i64(cur, r.amount, &next) || next < 0LL) {
                return std::unexpected(Error{FailureKind::Overflow, "E_GATE_SUB_OVERFLOW", "Donor balance underflow"});
            }
            cur = next;
        } else {
            add_ext(grp, wide_from_i64(r.amount), true);
        }

        if (!r.to_owner.is_null()) {
            const BalanceKey tk{r.to_owner, r.quantity, r.subtype_id};
            std::int64_t& cur = get_staged(tk);
            std::int64_t next = 0LL;
            if (!checked_add_i64(cur, r.amount, &next)) {
                return std::unexpected(
                    Error{FailureKind::Overflow, "E_GATE_ADD_OVERFLOW", "Recipient balance overflow"});
            }
            cur = next;
        } else {
            add_ext(grp, wide_from_i64(r.amount), false);
        }
    }

    // 128-bit exact conservation verification per touched (ConservedQuantity, subtype_id):
    // sum(fin_val - init_val) over all modified keys == ext_sources - ext_sinks (untouched keys contribute 0).
    if (use_flat) {
        for (std::size_t i = 0; i < flat_staged_n; ++i) {
            const auto& e = flat_staged[i];
            const WideInt128 delta = wide_sub(wide_from_i64(e.cur_val), wide_from_i64(e.init_val));
            bool found = false;
            for (std::size_t gi = 0; gi < flat_groups_n; ++gi) {
                auto& g = flat_groups[gi];
                if (g.key.quantity == e.key.quantity && g.key.subtype_id == e.key.subtype_id) {
                    g.net_delta = wide_add(g.net_delta, delta);
                    found = true;
                    break;
                }
            }
            if (!found) {
                flat_groups[flat_groups_n++] =
                    GroupBalanceDelta{StockGroupKey{e.key.quantity, e.key.subtype_id}, {}, {}, delta};
            }
        }
        for (std::size_t gi = 0; gi < flat_groups_n; ++gi) {
            const auto& g = flat_groups[gi];
            const WideInt128 expected_delta = wide_sub(g.ext_source, g.ext_sink);
            if (!wide_is_zero(wide_sub(expected_delta, g.net_delta))) {
                return std::unexpected(Error{FailureKind::InternalInvariant, "E_GATE_CONSERVATION",
                                             "128-bit zero-sum conservation check failed"});
            }
        }
        for (std::size_t i = 0; i < flat_staged_n; ++i) {
            const auto& e = flat_staged[i];
            if (e.it != balances_.end()) {
                e.it->second = e.cur_val;
            } else {
                balances_.emplace(e.key, e.cur_val);
            }
        }
    } else {
        for (const auto& [k, vals] : map_staged) {
            auto& arr = map_groups[StockGroupKey{k.quantity, k.subtype_id}];
            arr[2] = wide_add(arr[2], wide_sub(wide_from_i64(vals.second), wide_from_i64(vals.first)));
        }
        for (const auto& [grp, arr] : map_groups) {
            (void)grp;
            if (!wide_is_zero(wide_sub(wide_sub(arr[0], arr[1]), arr[2]))) {
                return std::unexpected(Error{FailureKind::InternalInvariant, "E_GATE_CONSERVATION",
                                             "128-bit zero-sum conservation check failed"});
            }
        }
        for (const auto& [k, vals] : map_staged) {
            balances_[k] = vals.second;
        }
    }
    const std::int64_t tick = std::ranges::max_element(receipts, {}, &FluxReceipt::tick)->tick;
    if (latest_.ids.count == 0u) {
        latest_.from_tick = tick;
    } else if (tick - latest_.from_tick >= kReceiptKnownTicks) {
        std::swap(before_, latest_);
        latest_.ids.clear_for(before_.ids.count);
        latest_.from_tick = tick;
    }
    for (const FluxReceipt& r : receipts)
        latest_.add(r.transaction_id);
    kept_.insert(kept_.end(), receipts.begin(), receipts.end());
    ++revision_;
    return {};
}

void ConservationGate::Known::add(StableId id) {
    ids.reserve_for(ids.count + 1u);
    ids.insert_unchecked(id);
}

std::vector<FluxReceipt> ConservationGate::committed_receipts_of(std::int64_t tick) const {
    std::vector<FluxReceipt> of;
    std::ranges::copy_if(kept_, std::back_inserter(of), [&](const FluxReceipt& r) { return r.tick == tick; });
    return of;
}

void ConservationGate::keep_receipts_from(std::int64_t tick) {
    std::erase_if(kept_, [&](const FluxReceipt& r) { return r.tick < tick; });
}

void ConservationGate::restore_committed_ledger(std::span<const FluxReceipt> receipts, std::uint64_t rev,
                                                std::int64_t now_tick) {
    before_.ids.clear_for(0u);
    latest_.ids.clear_for(receipts.size());
    kept_.clear();
    for (const auto& r : receipts) {
        if (r.transaction_id.is_null()) continue;
        latest_.add(r.transaction_id);
        kept_.push_back(r);
    }
    before_.from_tick = latest_.from_tick = now_tick;
    revision_ = rev;
}

void ConservationGate::clear() noexcept {
    *this = {};
}

} // namespace islwe::tx
