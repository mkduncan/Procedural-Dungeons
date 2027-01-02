#include "islwe/world/flux_ledger.hpp"

#include <algorithm>
#include <array>
#include <atomic>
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

std::uint64_t ConservationGate::Numbering::next() noexcept {
    static std::atomic<std::uint64_t> last{0u};
    return last.fetch_add(1u, std::memory_order_relaxed) + 1u;
}

FluxAccount ConservationGate::find(StableId owner, Stock stock) const noexcept {
    if (account_slots_.empty()) return kOutsideAccount;
    const std::size_t mask = account_slots_.size() - 1u;
    std::size_t idx = (FlatTxIdSet::hash_id(owner) + static_cast<std::size_t>(stock.quantity) * 0x9E3779B1u +
                       stock.subtype_id * 0x85EBCA6Bu) &
                      mask;
    while (account_slots_[idx] != 0u) {
        const FluxAccount a = account_slots_[idx] - 1u;
        if (owners_[a] == owner && stocks_[accounts_[a].stock] == stock) return a;
        idx = (idx + 1u) & mask;
    }
    return kOutsideAccount;
}

FluxAccount ConservationGate::account(StableId owner, ConservedQuantity quantity, std::uint32_t subtype_id,
                                      FluxAccount guess) {
    const Stock stock{quantity, subtype_id};
    if (guess < accounts_.size() && owners_[guess] == owner && stocks_[accounts_[guess].stock] == stock) return guess;
    if (const FluxAccount known = find(owner, stock); known != kOutsideAccount) return known;
    const auto it = std::ranges::find(stocks_, stock);
    const auto number = static_cast<std::uint32_t>(it - stocks_.begin());
    if (it == stocks_.end()) stocks_.push_back(stock);
    accounts_.push_back(Account{0LL, number, false});
    owners_.push_back(owner);
    const auto put = [&](FluxAccount a) {
        const Stock& of = stocks_[accounts_[a].stock];
        const std::size_t mask = account_slots_.size() - 1u;
        std::size_t idx = (FlatTxIdSet::hash_id(owners_[a]) + static_cast<std::size_t>(of.quantity) * 0x9E3779B1u +
                           of.subtype_id * 0x85EBCA6Bu) &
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

namespace {

StableId id_of(const WorldKey& world_key, std::int64_t tick, const FluxLine& line) {
    std::array<std::uint8_t, 16> scope{};
    encode_u32_le(scope.data(), line.scope);
    encode_i64_le(scope.data() + 4u, tick);
    return derive_stable_id_v3(world_key, line.tag, 10u, scope, line.ordinal);
}

} // namespace

FluxReceipt ConservationGate::receipt_of(const FluxBook& book, const FluxLine& line) const {
    if (line.tag == nullptr) return book.whole[static_cast<std::size_t>(line.ordinal)];
    const StableId from = line.from == kOutsideAccount ? StableId{} : owners_[line.from];
    const StableId to = line.to == kOutsideAccount ? StableId{} : owners_[line.to];
    const Stock& stock = stocks_[accounts_[line.from == kOutsideAccount ? line.to : line.from].stock];
    return FluxReceipt{id_of(book.world_key, book.tick, line),
                       line.by_passage ? StableId{0x434F4E44ull, line.scope + 1ull} : (to.is_null() ? from : to),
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
            const Known::Lines& book = known->books[known->told];
            known->ids_of_lines.reserve_for(known->own_lines);
            book.origins->for_each([&](const FluxLine& line) {
                if (line.tag != nullptr) known->ids_of_lines.insert_unchecked(id_of(book.world_key, book.tick, line));
            });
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
    latest_->add(*book);
    kept_.push_back(std::move(book));
    ++revision_;
    return {};
}

// Takes each amount from its donor and gives it to its receiver, or changes nothing and says why not (§4.2). What a
// line takes from one account it gives to the other, so that each stock grows by what comes from outside and shrinks by
// what goes there, and by nothing else. Only a line between two stocks could change that, and the sum of those is
// taken.
Result<void> ConservationGate::move(const FluxBook& book) {
    std::vector<FluxAccount> opened;
    std::vector<WideInt128> across; // What the lines between two stocks brought to each
    std::size_t done = 0;
    const auto told = [&](FluxLines::Move m) { // With the accounts of a whole receipt
        if (m.from != FluxLines::kWholeReceipt) return m;
        const FluxReceipt& r = book.whole[static_cast<std::size_t>(m.amount)];
        const auto of = [&](StableId owner) {
            return owner.is_null() ? kOutsideAccount : account(owner, r.quantity, r.subtype_id);
        };
        const FluxAccount from = of(r.from_owner);
        return FluxLines::Move{r.amount, from, of(r.to_owner)};
    };
    const auto at = [&](FluxAccount a) -> Account& {
        Account& account = accounts_[a];
        if (!account.open) {
            account.open = true;
            opened.push_back(a);
        }
        return account;
    };
    const auto refuse = [&](FailureKind kind, const char* code, const char* why) -> Result<void> {
        const auto give = [&](FluxAccount a, std::uint64_t amount) { // In between it may come to more than there can be
            accounts_[a].amount = static_cast<std::int64_t>(static_cast<std::uint64_t>(accounts_[a].amount) + amount);
        };
        for (const auto& block : book.lines.moves())
            for (std::size_t i = 0; i < block.size() && done > 0u; ++i, --done) {
                const FluxLines::Move m = told(block[i]);
                if (m.from != kOutsideAccount) give(m.from, static_cast<std::uint64_t>(m.amount));
                if (m.to != kOutsideAccount) give(m.to, 0ull - static_cast<std::uint64_t>(m.amount));
            }
        for (const FluxAccount a : opened)
            accounts_[a].open = false;
        return std::unexpected(Error{kind, code, why});
    };

    for (const auto& block : book.lines.moves())
        for (const FluxLines::Move& move : block) {
            const auto [amount, from, to] = told(move);
            if (amount < 0LL || (from == kOutsideAccount && to == kOutsideAccount))
                return refuse(FailureKind::InputValidation, "E_GATE_BAD_RECEIPT", "Invalid FluxReceipt fields");
            if (from != kOutsideAccount) {
                Account& donor = at(from);
                if (donor.amount < amount)
                    return refuse(FailureKind::UnsatisfiableConstraint, "E_GATE_NEG_BAL",
                                  "Donor balance insufficient for FluxReceipt debit");
                donor.amount -= amount;
            }
            if (to != kOutsideAccount) {
                Account& receiver = at(to);
                std::int64_t next = 0LL;
                if (!checked_add_i64(receiver.amount, amount, &next)) {
                    if (from != kOutsideAccount) accounts_[from].amount += amount;
                    return refuse(FailureKind::Overflow, "E_GATE_ADD_OVERFLOW", "Recipient balance overflow");
                }
                receiver.amount = next;
                if (from != kOutsideAccount && accounts_[from].stock != receiver.stock) {
                    across.resize(stocks_.size());
                    WideInt128 &less = across[accounts_[from].stock], &more = across[receiver.stock];
                    less = wide_sub(less, wide_from_i64(amount));
                    more = wide_add(more, wide_from_i64(amount));
                }
            }
            ++done;
        }
    if (!std::ranges::all_of(across, wide_is_zero))
        return refuse(FailureKind::InternalInvariant, "E_GATE_CONSERVATION",
                      "128-bit zero-sum conservation check failed");
    return {};
}

void ConservationGate::Known::add(const FluxBook& book) {
    ids.reserve_for(ids.count + book.whole.size());
    for (const FluxReceipt& r : book.whole)
        ids.insert_unchecked(r.transaction_id);
    if (!book.has_own_lines()) return;
    books.push_back({book.world_key, book.tick, book.lines.origins()});
    own_lines += book.lines.size() - book.whole.size();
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
    book.lines.for_each([&](const FluxLine& line) { of.push_back(receipt_of(book, line)); });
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
        book->lines.for_each([&](const FluxLine& line) {
            if ((line.tag == nullptr ? book->whole[static_cast<std::size_t>(line.ordinal)].tick : book->tick) == tick)
                of.push_back(receipt_of(*book, line));
        });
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
            book->lines.for_each([&](const FluxLine& line) {
                if (line.tag != nullptr) {
                    if (book->tick >= tick) rest->lines.push_back(line);
                } else if (const auto& r = book->whole[static_cast<std::size_t>(line.ordinal)]; r.tick >= tick) {
                    rest->add(r);
                }
            });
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
        latest_->add(*book);
        kept_.push_back(book);
    }
    before_->from_tick = latest_->from_tick = now_tick;
    revision_ = rev;
}

void ConservationGate::clear() noexcept {
    *this = {};
}

} // namespace islwe::tx
