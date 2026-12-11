#include "islwe/world/flux_ledger.hpp"

#include <algorithm>
#include <limits>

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
    return r;
}

Result<std::vector<std::uint8_t>> serialize_upgx_batch(std::span<const FluxReceipt> receipts) {
    for (const auto& r : receipts) {
        if (!is_valid_conserved_quantity(r.quantity) || r.amount < 0LL) {
            return std::unexpected(Error{FailureKind::InputValidation, "E_UPGX_INVALID_RECEIPT",
                                         "Invalid ConservedQuantity or negative amount in UPGX batch"});
        }
    }

    const std::uint64_t receipt_count = static_cast<std::uint64_t>(receipts.size());
    std::vector<std::uint8_t> payload;
    payload.reserve(8u + receipts.size() * kFluxReceiptWireBytes);
    append_u64_le(payload, receipt_count);
    for (const auto& r : receipts) {
        const auto wire = serialize_flux_receipt(r);
        payload.insert(payload.end(), wire.begin(), wire.end());
    }

    const std::uint64_t payload_bytes = static_cast<std::uint64_t>(payload.size());
    const Blake3Hash payload_hash = blake3_hash(payload);

    std::vector<std::uint8_t> out;
    out.reserve(kUpgxHeaderBytes + payload.size());
    append_u32_le(out, kUpgxMagic);
    append_u16_le(out, kUpgxMajor);
    append_u16_le(out, kUpgxMinor);
    append_u32_le(out, kUpgxKindReceiptBatch);
    append_u32_le(out, 0u); // flags MUST be 0
    append_u64_le(out, payload_bytes);
    out.insert(out.end(), payload_hash.begin(), payload_hash.end());
    out.insert(out.end(), payload.begin(), payload.end());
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

    std::map<BalanceKey, std::int64_t> staged_balances;
    auto read_staged = [&](const BalanceKey& k) -> std::int64_t {
        if (auto it = staged_balances.find(k); it != staged_balances.end()) return it->second;
        if (auto it = balances_.find(k); it != balances_.end()) return it->second;
        return 0LL;
    };

    std::set<StableId> batch_tx_ids;
    std::map<StockGroupKey, WideInt128> ext_sources;
    std::map<StockGroupKey, WideInt128> ext_sinks;
    std::set<StockGroupKey> touched_groups;

    for (const auto& r : receipts) {
        if (r.transaction_id.is_null() || !is_valid_conserved_quantity(r.quantity) || r.amount < 0LL ||
            (r.from_owner.is_null() && r.to_owner.is_null())) {
            return std::unexpected(
                Error{FailureKind::InputValidation, "E_GATE_BAD_RECEIPT", "Invalid FluxReceipt fields"});
        }
        if (committed_tx_ids_.contains(r.transaction_id) || !batch_tx_ids.insert(r.transaction_id).second) {
            return std::unexpected(
                Error{FailureKind::InputValidation, "E_GATE_DUP_TX", "Duplicate FluxReceipt transaction_id"});
        }

        const StockGroupKey grp{r.quantity, r.subtype_id};
        touched_groups.insert(grp);

        if (!r.from_owner.is_null()) {
            const BalanceKey fk{r.from_owner, r.quantity, r.subtype_id};
            const std::int64_t cur = read_staged(fk);
            if (cur < r.amount) {
                return std::unexpected(Error{FailureKind::UnsatisfiableConstraint, "E_GATE_NEG_BAL",
                                             "Donor balance insufficient for FluxReceipt debit"});
            }
            std::int64_t next = 0LL;
            if (!checked_sub_i64(cur, r.amount, &next) || next < 0LL) {
                return std::unexpected(Error{FailureKind::Overflow, "E_GATE_SUB_OVERFLOW", "Donor balance underflow"});
            }
            staged_balances[fk] = next;
        } else {
            ext_sources[grp] = wide_add(ext_sources[grp], wide_from_i64(r.amount));
        }

        if (!r.to_owner.is_null()) {
            const BalanceKey tk{r.to_owner, r.quantity, r.subtype_id};
            const std::int64_t cur = read_staged(tk);
            std::int64_t next = 0LL;
            if (!checked_add_i64(cur, r.amount, &next)) {
                return std::unexpected(
                    Error{FailureKind::Overflow, "E_GATE_ADD_OVERFLOW", "Recipient balance overflow"});
            }
            staged_balances[tk] = next;
        } else {
            ext_sinks[grp] = wide_add(ext_sinks[grp], wide_from_i64(r.amount));
        }
    }

    // 128-bit exact conservation verification per touched (ConservedQuantity, subtype_id)
    for (const auto& grp : touched_groups) {
        WideInt128 init_sum{};
        WideInt128 final_sum{};
        for (const auto& [k, init_val] : balances_) {
            if (k.quantity == grp.quantity && k.subtype_id == grp.subtype_id) {
                init_sum = wide_add(init_sum, wide_from_i64(init_val));
                const auto sit = staged_balances.find(k);
                const std::int64_t fin_val = (sit != staged_balances.end()) ? sit->second : init_val;
                final_sum = wide_add(final_sum, wide_from_i64(fin_val));
            }
        }
        for (const auto& [k, fin_val] : staged_balances) {
            if (k.quantity == grp.quantity && k.subtype_id == grp.subtype_id && !balances_.contains(k)) {
                final_sum = wide_add(final_sum, wide_from_i64(fin_val));
            }
        }
        const WideInt128 expected = wide_sub(wide_add(init_sum, ext_sources[grp]), ext_sinks[grp]);
        const WideInt128 diff = wide_sub(expected, final_sum);
        if (!wide_is_zero(diff)) {
            return std::unexpected(Error{FailureKind::InternalInvariant, "E_GATE_CONSERVATION",
                                         "128-bit zero-sum conservation check failed"});
        }
    }

    for (const auto& [k, val] : staged_balances) {
        balances_[k] = val;
    }
    committed_tx_ids_.insert(batch_tx_ids.begin(), batch_tx_ids.end());
    ledger_.insert(ledger_.end(), receipts.begin(), receipts.end());
    ++revision_;
    return {};
}

void ConservationGate::restore_committed_ledger(std::vector<FluxReceipt> receipts, std::uint64_t rev) {
    committed_tx_ids_.clear();
    for (const auto& r : receipts) {
        if (!r.transaction_id.is_null()) committed_tx_ids_.insert(r.transaction_id);
    }
    ledger_ = std::move(receipts);
    revision_ = rev;
}

void ConservationGate::clear() noexcept {
    balances_.clear();
    committed_tx_ids_.clear();
    ledger_.clear();
    revision_ = 0u;
}

} // namespace islwe::tx
