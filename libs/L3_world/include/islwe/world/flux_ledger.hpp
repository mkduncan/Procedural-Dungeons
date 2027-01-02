#pragma once

#include "islwe/core/apart.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace islwe::tx {

enum class ConservedQuantity : std::uint16_t {
    MassMg = 1,
    EnergyMilliJ = 2,
    WaterMilliliters = 3,
    GasMicromoles = 4,
    GoodGrams = 5,
    BiomassMg = 6,
    CurrencyUnits = 7,
    UniqueArtifactCustody = 8,
};

inline constexpr std::size_t kFluxReceiptWireBytes = 86u;
inline constexpr std::size_t kUpgxHeaderBytes = 56u;
inline constexpr std::uint32_t kUpgxMagic = 0x58475055u; // "UPGX" LE
inline constexpr std::uint16_t kUpgxMajor = 3u;
inline constexpr std::uint16_t kUpgxMinor = 0u;
inline constexpr std::uint32_t kUpgxKindReceiptBatch = 1u;

// Packed wire encoding (§4.2):
// 4x16B StableIds (64B) + i64 tick (8B) + u16 quantity (2B) + u32 subtype_id (4B) + i64 amount (8B) = EXACT 86 BYTES.
// Serialized strictly field-by-field in little-endian order (never raw sizeof(FluxReceipt) struct dump).
struct FluxReceipt {
    StableId transaction_id{};
    StableId interface_id{};
    StableId from_owner{}; // Null StableId only if explicit WorldLaw ExternalSource
    StableId to_owner{};   // Null StableId only if explicit WorldLaw ExternalSink
    std::int64_t tick{0};
    ConservedQuantity quantity{ConservedQuantity::MassMg};
    std::uint32_t subtype_id{0}; // GoodId, GasSpeciesId, SpeciesId, or Artifact lo-hash
    std::int64_t amount{0};      // Strictly >= 0; direction is from_owner -> to_owner

    friend constexpr bool operator==(const FluxReceipt&, const FluxReceipt&) noexcept = default;
};

[[nodiscard]] constexpr bool is_valid_conserved_quantity(ConservedQuantity q) noexcept {
    const auto v = static_cast<std::uint16_t>(q);
    return v >= static_cast<std::uint16_t>(ConservedQuantity::MassMg) &&
           v <= static_cast<std::uint16_t>(ConservedQuantity::UniqueArtifactCustody);
}

[[nodiscard]] std::array<std::uint8_t, kFluxReceiptWireBytes> serialize_flux_receipt(const FluxReceipt& r) noexcept;
[[nodiscard]] Result<FluxReceipt> deserialize_flux_receipt(std::span<const std::uint8_t> bytes);

[[nodiscard]] Result<std::vector<std::uint8_t>> serialize_upgx_batch(std::span<const FluxReceipt> receipts);
[[nodiscard]] Result<std::vector<FluxReceipt>> deserialize_upgx_batch(std::span<const std::uint8_t> bytes,
                                                                      std::size_t max_raw_bytes = (64u << 20));

// So long a gate knows a receipt (§4.2): one second of the world. A receipt is committed in the step that makes it, or
// between that step and the next.
inline constexpr std::int64_t kReceiptKnownTicks = 120'000;

// An account of a gate: one stock of one owner. Its number is the same as long as the gate lives.
using FluxAccount = std::uint32_t;
inline constexpr FluxAccount kOutsideAccount = 0xFFFFFFFFu; // Outside the world: no owner

// A receipt as the step of the world writes it. A step makes thousands, and nearly none is ever read, so that what
// can be told from the line is made only when somebody asks for the receipt: its id, which comes from the running
// number of the world, and its owners.
struct FluxLine {
    const char* tag{
        nullptr}; // What its id is derived from. None: a whole receipt, and `ordinal` is its place among them
    std::uint64_t ordinal{0};
    std::int64_t amount{0};
    FluxAccount from{kOutsideAccount};
    FluxAccount to{kOutsideAccount};
    std::uint32_t scope{0};   // The room or the passage
    std::uint32_t passage{0}; // One more than the number of the passage that the interface is. None: the receiver is it
};

// The receipts of one batch, in their order
struct FluxBook {
    WorldKey world_key{};
    std::int64_t tick{0}; // Of every line that is no whole receipt
    std::vector<FluxLine> lines;
    std::vector<FluxReceipt> whole;

    [[nodiscard]] bool empty() const noexcept { return lines.empty(); }
    [[nodiscard]] bool has_own_lines() const noexcept { return lines.size() > whole.size(); }
    void add(const FluxReceipt& r) {
        lines.push_back(FluxLine{nullptr, whole.size()});
        whole.push_back(r);
    }
};

// Atomic 128-bit zero-sum transaction verifier (§4.2).
// Rejects any invalid, negative, overflowing, duplicate, nonzero-flag, or stale batch cleanly without mutating state.
// A receipt that comes again is refused while the gate knows it, and after that by its tick.
class ConservationGate {
public:
    [[nodiscard]] Result<void> set_balance(StableId owner, ConservedQuantity quantity, std::uint32_t subtype_id,
                                           std::int64_t amount);
    [[nodiscard]] bool has_balance(StableId owner, ConservedQuantity quantity, std::uint32_t subtype_id) const noexcept;
    [[nodiscard]] std::int64_t balance(StableId owner, ConservedQuantity quantity,
                                       std::uint32_t subtype_id) const noexcept;
    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }

    // The number of an account, for the lines of a book. It has no balance before set_balance, seed or a receipt.
    // `guess` is what it was the last time.
    [[nodiscard]] FluxAccount account(StableId owner, ConservedQuantity quantity, std::uint32_t subtype_id,
                                      FluxAccount guess = kOutsideAccount);
    // Gives an account that has no balance yet this one
    void seed(FluxAccount account, std::int64_t amount) noexcept {
        Account& a = accounts_[account];
        if (a.open) return;
        a.open = true;
        a.amount = std::max<std::int64_t>(0LL, amount);
    }

    // Those that it still keeps whole, for a save and for whoever asks what moved. Each step of the world lets go of
    // those from before the last one.
    [[nodiscard]] std::vector<FluxReceipt> committed_receipts() const;
    [[nodiscard]] std::vector<FluxReceipt> committed_receipts_of(std::int64_t tick) const;
    [[nodiscard]] std::vector<FluxReceipt> receipts_of(const FluxBook& book) const;
    void keep_receipts_from(std::int64_t tick);
    // Whether it was given a whole receipt with this id. The ids of the other lines come from the running number of the
    // world, and nobody else makes one of them.
    [[nodiscard]] bool knows(StableId transaction_id) const noexcept {
        return latest_->ids.contains(transaction_id) || before_->ids.contains(transaction_id);
    }
    // How many it knows: those of the last one to two kReceiptKnownTicks
    [[nodiscard]] std::size_t known_receipts() const noexcept { return before_->count() + latest_->count(); }
    [[nodiscard]] std::size_t room_for_ids() const noexcept {
        return (before_->ids.slots.size() + latest_->ids.slots.size()) / 2u;
    }

    [[nodiscard]] Result<void> commit_batch(std::span<const FluxReceipt> receipts, std::uint64_t expected_revision,
                                            std::uint32_t flags = 0u);
    // The same for a book of the world itself, whose accounts are those of this gate. It keeps the book. The ids in it
    // are new: they come from the running number of the world, or were compared by `knows`. What comes from elsewhere
    // goes through commit_batch, which compares an id with those of every line too.
    [[nodiscard]] Result<void> commit_book(std::shared_ptr<const FluxBook> book);
    // After loading, `receipts` are those of the save, and every receipt from before `now_tick` counts as committed.
    void restore_committed_ledger(std::span<const FluxReceipt> receipts, std::uint64_t rev, std::int64_t now_tick);
    void clear() noexcept;

private:
    struct Stock {
        ConservedQuantity quantity{ConservedQuantity::MassMg};
        std::uint32_t subtype_id{0};

        friend bool operator==(const Stock&, const Stock&) noexcept = default;
    };
    struct Account {
        StableId owner{};
        std::int64_t amount{0};
        std::uint32_t stock{0};      // Its place in stocks_
        std::uint32_t touched_by{0}; // The last batch that moved something here
        bool open{false};            // Whether it has a balance
    };

    // Deterministic flat open-addressed set for non-null StableId deduplication (never iterated; empty == is_null()).
    struct FlatTxIdSet {
        std::vector<StableId> slots;
        std::size_t count{0};

        [[nodiscard]] static std::size_t hash_id(StableId id) noexcept {
            const std::uint64_t x = (id.hi * 0x9E3779B97F4A7C15ull) ^ (id.lo * 0xBF58476D1CE4E5B9ull);
            return static_cast<std::size_t>(x ^ (x >> 32));
        }
        [[nodiscard]] bool contains(StableId id) const noexcept {
            if (slots.empty()) return false;
            const std::size_t mask = slots.size() - 1u;
            std::size_t idx = hash_id(id) & mask;
            while (!slots[idx].is_null()) {
                if (slots[idx] == id) return true;
                idx = (idx + 1u) & mask;
            }
            return false;
        }
        void reserve_for(std::size_t needed) {
            if (slots.size() >= needed * 2u) return;
            std::size_t cap = slots.empty() ? 256u : slots.size() * 2u;
            while (cap < needed * 2u)
                cap *= 2u;
            std::vector<StableId> next(cap);
            const std::size_t mask = cap - 1u;
            for (const StableId s : slots) {
                if (s.is_null()) continue;
                std::size_t idx = hash_id(s) & mask;
                while (!next[idx].is_null())
                    idx = (idx + 1u) & mask;
                next[idx] = s;
            }
            slots = std::move(next);
        }
        void insert_unchecked(StableId id) noexcept {
            const std::size_t mask = slots.size() - 1u;
            std::size_t idx = hash_id(id) & mask;
            while (!slots[idx].is_null()) {
                if (slots[idx] == id) return;
                idx = (idx + 1u) & mask;
            }
            slots[idx] = id;
            ++count;
        }
        // Empty, for about as many as `next`. It lets go of slots when that many need less than half of them, after a
        // second in which the world booked more than usual.
        void clear_for(std::size_t next) {
            if (slots.size() > 4'096u && slots.size() > next * 4u) slots = {};
            std::fill(slots.begin(), slots.end(), StableId{});
            count = 0u;
            reserve_for(next);
        }
    };
    struct Known {
        FlatTxIdSet ids;                                    // Of the whole receipts
        std::vector<std::shared_ptr<const FluxBook>> books; // With the other lines
        std::size_t own_lines{0};
        FlatTxIdSet ids_of_lines; // Made only when a receipt from elsewhere is compared with them,
        std::size_t told{0};      // for so many of the books
        std::int64_t from_tick{std::numeric_limits<std::int64_t>::min()}; // Every receipt from here on is known

        [[nodiscard]] std::size_t count() const noexcept { return ids.count + own_lines; }
        void add(const std::shared_ptr<const FluxBook>& book);
        void clear_for(std::size_t next);
    };

    [[nodiscard]] FluxAccount find(StableId owner, Stock stock) const noexcept;
    [[nodiscard]] FluxReceipt receipt_of(const FluxBook& book, const FluxLine& line) const;
    [[nodiscard]] bool booked(StableId transaction_id);
    [[nodiscard]] Result<void> move(const FluxBook& book);

    std::vector<Account> accounts_;
    std::vector<std::uint32_t> account_slots_; // An open-addressed table: one more than the number of the account
    std::vector<Stock> stocks_;
    std::uint32_t batches_{0};
    Apart<Known> before_, latest_; // When latest_ holds kReceiptKnownTicks, before_ is forgotten and takes its place.
    std::vector<std::shared_ptr<const FluxBook>> kept_;
    std::uint64_t revision_{0};
};

} // namespace islwe::tx
