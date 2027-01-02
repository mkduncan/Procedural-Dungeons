#include "islwe/world/flux_ledger.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <utility>

namespace islwe::tx {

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

FluxAccount ConservationGate::find(StableId owner, Stock stock) const noexcept {
    if (account_slots_.empty()) return kOutsideAccount;
    const std::size_t mask = account_slots_.size() - 1u;
    std::size_t idx = (FlatTxIdSet::hash_id(owner) + static_cast<std::size_t>(stock.quantity) * 0x9E3779B1u +
                       stock.subtype_id * 0x85EBCA6Bu) &
                      mask;
    while (account_slots_[idx] != 0u) {
        const Account& a = accounts_[account_slots_[idx] - 1u];
        if (a.owner == owner && stocks_[a.stock] == stock) return account_slots_[idx] - 1u;
        idx = (idx + 1u) & mask;
    }
    return kOutsideAccount;
}

FluxAccount ConservationGate::account(StableId owner, ConservedQuantity quantity, std::uint32_t subtype_id,
                                      FluxAccount guess) {
    const Stock stock{quantity, subtype_id};
    if (guess < accounts_.size() && accounts_[guess].owner == owner && stocks_[accounts_[guess].stock] == stock)
        return guess;
    if (const FluxAccount known = find(owner, stock); known != kOutsideAccount) return known;
    const auto it = std::ranges::find(stocks_, stock);
    const auto number = static_cast<std::uint32_t>(it - stocks_.begin());
    if (it == stocks_.end()) stocks_.push_back(stock);
    accounts_.push_back(Account{owner, 0LL, number, 0u, false});
    const auto put = [&](FluxAccount a) {
        const Stock& of = stocks_[accounts_[a].stock];
        const std::size_t mask = account_slots_.size() - 1u;
        std::size_t idx = (FlatTxIdSet::hash_id(accounts_[a].owner) +
                           static_cast<std::size_t>(of.quantity) * 0x9E3779B1u + of.subtype_id * 0x85EBCA6Bu) &
                          mask;
        while (account_slots_[idx] != 0u)
            idx = (idx + 1u) & mask;
        account_slots_[idx] = a + 1u;
    };
    if (account_slots_.size() < accounts_.size() * 2u) {
        account_slots_.assign(std::max<std::size_t>(256u, account_slots_.size() * 2u), 0u);
        for (FluxAccount a = 0; a < accounts_.size(); ++a)
            put(a);
    } else {
        put(static_cast<FluxAccount>(accounts_.size() - 1u));
    }
    return static_cast<FluxAccount>(accounts_.size() - 1u);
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
    Account& a = accounts_[account(owner, quantity, subtype_id)];
    a.amount = amount;
    a.open = true;
    return {};
}

bool ConservationGate::has_balance(StableId owner, ConservedQuantity quantity,
                                   std::uint32_t subtype_id) const noexcept {
    const FluxAccount a = find(owner, Stock{quantity, subtype_id});
    return a != kOutsideAccount && accounts_[a].open;
}

std::int64_t ConservationGate::balance(StableId owner, ConservedQuantity quantity,
                                       std::uint32_t subtype_id) const noexcept {
    const FluxAccount a = find(owner, Stock{quantity, subtype_id});
    return a != kOutsideAccount ? accounts_[a].amount : 0LL;
}

FluxReceipt ConservationGate::receipt_of(const FluxBook& book, const FluxLine& line) const {
    if (line.tag == nullptr) return book.whole[static_cast<std::size_t>(line.ordinal)];
    const StableId from = line.from == kOutsideAccount ? StableId{} : accounts_[line.from].owner;
    const StableId to = line.to == kOutsideAccount ? StableId{} : accounts_[line.to].owner;
    const Stock& stock = stocks_[accounts_[line.from == kOutsideAccount ? line.to : line.from].stock];
    std::array<std::uint8_t, 16> scope{};
    encode_u32_le(scope.data(), line.scope);
    encode_i64_le(scope.data() + 4u, book.tick);
    return FluxReceipt{derive_stable_id_v3(book.world_key, line.tag, 10u, scope, line.ordinal),
                       line.passage != 0u ? StableId{0x434F4E44ull, line.passage} : (to.is_null() ? from : to),
                       from,
                       to,
                       book.tick,
                       stock.quantity,
                       stock.subtype_id,
                       line.amount};
}

// Whether one of the lines has this id, whatever the receipt says besides
bool ConservationGate::booked(StableId transaction_id) {
    for (Known* known : {&*latest_, &*before_}) {
        for (; known->told < known->books.size(); ++known->told) {
            const FluxBook& book = *known->books[known->told];
            known->ids_of_lines.reserve_for(known->ids_of_lines.count + book.lines.size());
            for (const FluxLine& line : book.lines)
                if (line.tag != nullptr) known->ids_of_lines.insert_unchecked(receipt_of(book, line).transaction_id);
        }
        if (known->ids_of_lines.contains(transaction_id)) return true;
    }
    return false;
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
    for (const FluxReceipt& r : receipts)
        if (booked(r.transaction_id))
            return std::unexpected(
                Error{FailureKind::InputValidation, "E_GATE_DUP_TX", "Duplicate FluxReceipt transaction_id"});
    const auto book = std::make_shared<FluxBook>();
    book->lines.reserve(receipts.size());
    book->whole.reserve(receipts.size());
    for (const FluxReceipt& r : receipts)
        book->add(r);
    return commit_book(book);
}

Result<void> ConservationGate::commit_book(std::shared_ptr<const FluxBook> book) {
    if (book->empty()) {
        ++revision_;
        return {};
    }

    // Validate receipt fields & detect duplicates (against those it knows and within batch)
    const auto old = [] {
        return std::unexpected(Error{FailureKind::InputValidation, "E_GATE_OLD_TX",
                                     "FluxReceipt is older than the receipts that the gate knows"});
    };
    const auto again = [] {
        return std::unexpected(
            Error{FailureKind::InputValidation, "E_GATE_DUP_TX", "Duplicate FluxReceipt transaction_id"});
    };
    if (book->has_own_lines() && book->tick < before_->from_tick) return old();
    for (const FluxReceipt& r : book->whole) {
        if (r.transaction_id.is_null() || !is_valid_conserved_quantity(r.quantity) || r.amount < 0LL ||
            (r.from_owner.is_null() && r.to_owner.is_null())) {
            return std::unexpected(
                Error{FailureKind::InputValidation, "E_GATE_BAD_RECEIPT", "Invalid FluxReceipt fields"});
        }
        if (r.tick < before_->from_tick) return old();
        if (knows(r.transaction_id)) return again();
    }
    if (book->whole.size() > 1u) {
        std::vector<StableId> ids;
        ids.reserve(book->whole.size());
        for (const FluxReceipt& r : book->whole)
            ids.push_back(r.transaction_id);
        std::ranges::sort(ids);
        if (std::ranges::adjacent_find(ids) != ids.end()) return again();
    }

    if (auto moved = move(*book); !moved) return moved;

    std::int64_t tick = book->has_own_lines() ? book->tick : std::numeric_limits<std::int64_t>::min();
    for (const FluxReceipt& r : book->whole)
        tick = std::max(tick, r.tick);
    if (latest_->count() == 0u) {
        latest_->from_tick = tick;
    } else if (tick - latest_->from_tick >= kReceiptKnownTicks) {
        std::swap(before_, latest_);
        latest_->clear_for(before_->ids.count);
        latest_->from_tick = tick;
    }
    latest_->add(book);
    kept_.push_back(std::move(book));
    ++revision_;
    return {};
}

// Takes each amount from its donor and gives it to its receiver, or changes nothing and says why not
Result<void> ConservationGate::move(const FluxBook& book) {
    struct Touched {
        FluxAccount account{0};
        std::int64_t amount{0};
        bool open{false};
    };
    std::vector<Touched> touched;
    touched.reserve(book.lines.size());
    std::vector<WideInt128> from_outside, to_outside, gained;
    ++batches_;
    const auto touch = [&](FluxAccount a) -> Account& {
        Account& at = accounts_[a];
        if (at.touched_by != batches_) {
            at.touched_by = batches_;
            touched.push_back(Touched{a, at.amount, at.open});
            at.open = true;
        }
        return at;
    };
    const auto refuse = [&](FailureKind kind, const char* code, const char* why) -> Result<void> {
        for (const Touched& t : touched) {
            accounts_[t.account].amount = t.amount;
            accounts_[t.account].open = t.open;
        }
        return std::unexpected(Error{kind, code, why});
    };
    const auto outside = [&](std::vector<WideInt128>& sums, std::uint32_t stock, std::int64_t amount) {
        if (sums.size() < stocks_.size()) sums.resize(stocks_.size());
        sums[stock] = wide_add(sums[stock], wide_from_i64(amount));
    };

    for (const FluxLine& line : book.lines) {
        FluxAccount from = line.from, to = line.to;
        std::int64_t amount = line.amount;
        if (line.tag == nullptr) {
            const FluxReceipt& r = book.whole[static_cast<std::size_t>(line.ordinal)];
            from = r.from_owner.is_null() ? kOutsideAccount : account(r.from_owner, r.quantity, r.subtype_id);
            to = r.to_owner.is_null() ? kOutsideAccount : account(r.to_owner, r.quantity, r.subtype_id);
            amount = r.amount;
        }
        if (amount < 0LL || (from == kOutsideAccount && to == kOutsideAccount))
            return refuse(FailureKind::InputValidation, "E_GATE_BAD_RECEIPT", "Invalid FluxReceipt fields");
        if (from != kOutsideAccount) {
            Account& donor = touch(from);
            if (donor.amount < amount)
                return refuse(FailureKind::UnsatisfiableConstraint, "E_GATE_NEG_BAL",
                              "Donor balance insufficient for FluxReceipt debit");
            donor.amount -= amount;
            if (to == kOutsideAccount) outside(to_outside, donor.stock, amount);
        }
        if (to != kOutsideAccount) {
            Account& receiver = touch(to);
            std::int64_t next = 0LL;
            if (!checked_add_i64(receiver.amount, amount, &next))
                return refuse(FailureKind::Overflow, "E_GATE_ADD_OVERFLOW", "Recipient balance overflow");
            receiver.amount = next;
            if (from == kOutsideAccount) outside(from_outside, receiver.stock, amount);
        }
    }

    // 128-bit exact conservation verification per touched (ConservedQuantity, subtype_id):
    // sum(fin_val - init_val) over all modified keys == ext_sources - ext_sinks (untouched keys contribute 0).
    gained.resize(stocks_.size());
    for (const Touched& t : touched) {
        const Account& a = accounts_[t.account];
        gained[a.stock] = wide_add(gained[a.stock], wide_sub(wide_from_i64(a.amount), wide_from_i64(t.amount)));
    }
    from_outside.resize(stocks_.size());
    to_outside.resize(stocks_.size());
    for (std::size_t i = 0; i < stocks_.size(); ++i) {
        if (!wide_is_zero(wide_sub(wide_sub(from_outside[i], to_outside[i]), gained[i])))
            return refuse(FailureKind::InternalInvariant, "E_GATE_CONSERVATION",
                          "128-bit zero-sum conservation check failed");
    }
    return {};
}

void ConservationGate::Known::add(const std::shared_ptr<const FluxBook>& book) {
    ids.reserve_for(ids.count + book->whole.size());
    for (const FluxReceipt& r : book->whole)
        ids.insert_unchecked(r.transaction_id);
    if (!book->has_own_lines()) return;
    books.push_back(book);
    own_lines += book->lines.size() - book->whole.size();
}

void ConservationGate::Known::clear_for(std::size_t next) {
    ids.clear_for(next);
    books.clear();
    own_lines = 0u;
    ids_of_lines = {};
    told = 0u;
}

std::vector<FluxReceipt> ConservationGate::receipts_of(const FluxBook& book) const {
    std::vector<FluxReceipt> of;
    of.reserve(book.lines.size());
    for (const FluxLine& line : book.lines)
        of.push_back(receipt_of(book, line));
    return of;
}

std::vector<FluxReceipt> ConservationGate::committed_receipts() const {
    std::vector<FluxReceipt> all;
    for (const auto& book : kept_)
        std::ranges::copy(receipts_of(*book), std::back_inserter(all));
    return all;
}

std::vector<FluxReceipt> ConservationGate::committed_receipts_of(std::int64_t tick) const {
    std::vector<FluxReceipt> of;
    for (const auto& book : kept_)
        for (const FluxLine& line : book->lines)
            if ((line.tag == nullptr ? book->whole[static_cast<std::size_t>(line.ordinal)].tick : book->tick) == tick)
                of.push_back(receipt_of(*book, line));
    return of;
}

void ConservationGate::keep_receipts_from(std::int64_t tick) {
    std::vector<std::shared_ptr<const FluxBook>> kept;
    for (auto& book : kept_) {
        const bool own = book->has_own_lines();
        const auto whole_from_then = static_cast<std::size_t>(
            std::ranges::count_if(book->whole, [&](const FluxReceipt& r) { return r.tick >= tick; }));
        if (whole_from_then == book->whole.size() && (!own || book->tick >= tick)) {
            kept.push_back(std::move(book));
        } else if (whole_from_then > 0u || (own && book->tick >= tick)) {
            const auto rest = std::make_shared<FluxBook>();
            rest->world_key = book->world_key;
            rest->tick = book->tick;
            for (const FluxLine& line : book->lines) {
                if (line.tag != nullptr) {
                    if (book->tick >= tick) rest->lines.push_back(line);
                } else if (const auto& r = book->whole[static_cast<std::size_t>(line.ordinal)]; r.tick >= tick) {
                    rest->add(r);
                }
            }
            kept.push_back(rest);
        }
    }
    kept_ = std::move(kept);
}

void ConservationGate::restore_committed_ledger(std::span<const FluxReceipt> receipts, std::uint64_t rev,
                                                std::int64_t now_tick) {
    before_->clear_for(0u);
    latest_->clear_for(receipts.size());
    kept_.clear();
    const auto book = std::make_shared<FluxBook>();
    for (const auto& r : receipts)
        if (!r.transaction_id.is_null()) book->add(r);
    if (!book->empty()) {
        latest_->add(book);
        kept_.push_back(book);
    }
    before_->from_tick = latest_->from_tick = now_tick;
    revision_ = rev;
}

void ConservationGate::clear() noexcept {
    *this = {};
}

} // namespace islwe::tx
