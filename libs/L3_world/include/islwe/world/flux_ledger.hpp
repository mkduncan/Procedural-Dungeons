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
    std::uint32_t scope{0}; // The room or the passage
    bool by_passage{false}; // Whether the interface is the passage with this number. Otherwise it is the receiver
};

// The lines of a book, in blocks, so that a long book takes its memory piece by piece, and no line moves when another
// one comes. What moves stands apart from where it comes from: a gate compares ids for a second of the world, and needs
// only the second for them. So the first is used again after two steps, while the processor still has it at hand.
class FluxLines {
public:
    struct Move {
        std::int64_t amount; // Of a whole receipt its place among them
        FluxAccount from, to;
    };
    // The numbers of accounts that stand for a whole receipt
    static constexpr FluxAccount kWholeReceipt = 0xFFFFFFFEu;
    struct Origin {
        const char* tag;
        std::uint32_t scope;
        std::uint32_t ahead; // Of the first ordinal of its block, twice, and one more for the passage
    };
    struct Origins {
        struct Block {
            std::uint64_t first_ordinal{0};
            std::vector<Origin> of;
        };
        std::vector<Block> blocks;

        // Calls fn with each line, without what moves
        template <typename Fn> void for_each(Fn&& fn) const {
            for (const Block& block : blocks)
                for (const Origin& o : block.of)
                    fn(line_of(block, o));
        }
        [[nodiscard]] static FluxLine line_of(const Block& block, const Origin& o) noexcept {
            FluxLine line{};
            line.tag = o.tag;
            line.ordinal = block.first_ordinal + (o.ahead >> 1u);
            line.scope = o.scope;
            line.by_passage = (o.ahead & 1u) != 0u;
            return line;
        }
    };

    FluxLines() : origins_(std::make_shared<Origins>()) {}
    FluxLines(const FluxLines&) = delete;
    FluxLines& operator=(const FluxLines&) = delete;
    ~FluxLines() = default;

    void push_back(const FluxLine& line) {
        const bool whole = line.tag == nullptr;
        std::uint64_t ahead = whole || moves_.empty() ? 0u : line.ordinal - origins_->blocks.back().first_ordinal;
        if (moves_.empty() || moves_.back().size() == kLinesOfBlock || ahead >= kFarthest) {
            open(line.ordinal);
            ahead = 0u;
        }
        moves_.back().push_back(whole ? Move{static_cast<std::int64_t>(line.ordinal), kWholeReceipt, kWholeReceipt}
                                      : Move{line.amount, line.from, line.to});
        origins_->blocks.back().of.push_back(
            Origin{line.tag, line.scope, static_cast<std::uint32_t>(ahead << 1u) | (line.by_passage ? 1u : 0u)});
        ++size_;
    }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0u; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] std::shared_ptr<const Origins> origins() const noexcept { return origins_; }

    template <typename Fn> void for_each(Fn&& fn) const {
        for (std::size_t b = 0; b < moves_.size(); ++b) {
            const Origins::Block& block = origins_->blocks[b];
            for (std::size_t i = 0; i < moves_[b].size(); ++i) {
                FluxLine line = Origins::line_of(block, block.of[i]);
                const Move& m = moves_[b][i];
                if (line.tag == nullptr) {
                    line.ordinal = static_cast<std::uint64_t>(m.amount);
                } else {
                    line.amount = m.amount;
                    line.from = m.from;
                    line.to = m.to;
                }
                fn(line);
            }
        }
    }
    [[nodiscard]] std::span<const std::vector<Move>> moves() const noexcept { return moves_; }

private:
    static constexpr std::size_t kLinesOfBlock = 1'024u;
    static constexpr std::uint64_t kFarthest = 1ull << 31u;

    void open(std::uint64_t first_ordinal) {
        moves_.emplace_back().reserve(kLinesOfBlock);
        origins_->blocks.push_back({first_ordinal, {}});
        origins_->blocks.back().of.reserve(kLinesOfBlock);
    }

    std::vector<std::vector<Move>> moves_;
    std::shared_ptr<Origins> origins_;
    std::size_t size_{0};
};

// The receipts of one batch, in their order
struct FluxBook {
    WorldKey world_key{};
    std::int64_t tick{0}; // Of every line that is no whole receipt
    FluxLines lines;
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
    // As long as this stays the same, a number means the account that it meant before.
    [[nodiscard]] std::uint64_t numbering() const noexcept { return numbering_.value; }
    // Whether it has a balance. Before nobody has to count what there was.
    [[nodiscard]] bool is_open(FluxAccount account) const noexcept { return accounts_[account].open; }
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
    // Another one for each gate, for a copy too: both go on for themselves.
    struct Numbering {
        std::uint64_t value{next()};

        Numbering() = default;
        Numbering(const Numbering&) noexcept : Numbering() {}
        Numbering& operator=(const Numbering&) noexcept {
            value = next();
            return *this;
        }
        ~Numbering() = default;
        [[nodiscard]] static std::uint64_t next() noexcept;
    };
    struct Stock {
        ConservedQuantity quantity{ConservedQuantity::MassMg};
        std::uint32_t subtype_id{0};

        friend bool operator==(const Stock&, const Stock&) noexcept = default;
    };
    struct Account { // Its owner stands apart, since a step asks for thousands of amounts and for few owners
        std::int64_t amount{0};
        std::uint32_t stock{0}; // Its place in stocks_
        bool open{false};       // Whether it has a balance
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
        struct Lines {
            WorldKey world_key{};
            std::int64_t tick{0};
            std::shared_ptr<const FluxLines::Origins> origins;
        };
        FlatTxIdSet ids;          // Of the whole receipts
        std::vector<Lines> books; // The other lines
        std::size_t own_lines{0};
        FlatTxIdSet ids_of_lines; // Made only when a receipt from elsewhere is compared with them,
        std::size_t told{0};      // for so many of the books
        std::int64_t from_tick{std::numeric_limits<std::int64_t>::min()}; // Every receipt from here on is known

        [[nodiscard]] std::size_t count() const noexcept { return ids.count + own_lines; }
        void add(const FluxBook& book);
        void clear_for(std::size_t next);
    };

    [[nodiscard]] FluxAccount find(StableId owner, Stock stock) const noexcept;
    [[nodiscard]] FluxReceipt receipt_of(const FluxBook& book, const FluxLine& line) const;
    [[nodiscard]] bool booked(StableId transaction_id);
    [[nodiscard]] Result<void> move(const FluxBook& book);

    Numbering numbering_;
    std::vector<Account> accounts_;
    std::vector<StableId> owners_;             // Of the accounts
    std::vector<std::uint32_t> account_slots_; // An open-addressed table: one more than the number of the account
    std::vector<Stock> stocks_;
    Apart<Known> before_, latest_; // When latest_ holds kReceiptKnownTicks, before_ is forgotten and takes its place.
    std::vector<std::shared_ptr<const FluxBook>> kept_;
    std::uint64_t revision_{0};
};

} // namespace islwe::tx
