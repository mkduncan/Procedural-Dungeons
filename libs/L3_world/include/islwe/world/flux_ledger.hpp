#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <tuple>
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

// Atomic 128-bit zero-sum transaction verifier (§4.2).
// Rejects any invalid, negative, overflowing, duplicate, nonzero-flag, or stale batch cleanly without mutating state.
class ConservationGate {
public:
    [[nodiscard]] Result<void> set_balance(StableId owner, ConservedQuantity quantity, std::uint32_t subtype_id,
                                           std::int64_t amount);
    [[nodiscard]] bool has_balance(StableId owner, ConservedQuantity quantity, std::uint32_t subtype_id) const noexcept;
    [[nodiscard]] std::int64_t balance(StableId owner, ConservedQuantity quantity,
                                       std::uint32_t subtype_id) const noexcept;
    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
    [[nodiscard]] const std::vector<FluxReceipt>& committed_receipts() const noexcept { return ledger_; }

    [[nodiscard]] Result<void> commit_batch(std::span<const FluxReceipt> receipts, std::uint64_t expected_revision,
                                            std::uint32_t flags = 0u);
    void restore_committed_ledger(std::vector<FluxReceipt> receipts, std::uint64_t rev);
    void clear() noexcept;

private:
    struct BalanceKey {
        StableId owner{};
        ConservedQuantity quantity{ConservedQuantity::MassMg};
        std::uint32_t subtype_id{0};

        friend bool operator<(const BalanceKey& a, const BalanceKey& b) noexcept {
            const auto qa = static_cast<std::uint16_t>(a.quantity);
            const auto qb = static_cast<std::uint16_t>(b.quantity);
            return std::tie(a.owner, qa, a.subtype_id) < std::tie(b.owner, qb, b.subtype_id);
        }
        friend bool operator==(const BalanceKey&, const BalanceKey&) noexcept = default;
    };

    std::map<BalanceKey, std::int64_t> balances_;
    std::set<StableId> committed_tx_ids_;
    std::vector<FluxReceipt> ledger_;
    std::uint64_t revision_{0};
};

} // namespace islwe::tx
