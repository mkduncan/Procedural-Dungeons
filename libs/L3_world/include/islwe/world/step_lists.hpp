#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace islwe::world {

struct World;

// What belongs together in the step of the world: the rooms, roofs and passages of a place. Each place has a number, so
// that a step goes through every list once, and not through one list for each entry of another. It is no state of the
// world: `look` compares it with the channels and makes it anew when it no longer fits.
class StepLists {
public:
    static constexpr std::uint32_t kNowhere = 0xFFFFFFFFu;

    void look(const World& w);
    // While a step of the world lasts, no room, roof, passage or way comes or moves, so that one look is enough for all
    // its stages.
    class Held {
    public:
        explicit Held(World& w);
        ~Held();
        Held(const Held&) = delete;
        Held& operator=(const Held&) = delete;

    private:
        StepLists& lists_;
    };
    [[nodiscard]] bool fits(const World& w) const noexcept;

    // The accounts of a room in the ledger. One that is known is the right one, and has a balance. `air` holds each gas
    // and the heat. Those of its grid of cells may belong to another grid, since grids come and go: the gate compares
    // them with their owners (tx::ConservationGate::account).
    struct Accounts {
        using Number = std::uint32_t;
        using Air = std::array<Number, 9>;
        static constexpr Number kUnknown = 0xFFFFFFFFu;
        static constexpr Air kNone{kUnknown, kUnknown, kUnknown, kUnknown, kUnknown,
                                   kUnknown, kUnknown, kUnknown, kUnknown};

        Number water{kUnknown}, wall_heat{kUnknown}, dissolved{kUnknown}, ice{kUnknown}, latent_heat{kUnknown},
            acid_heat{kUnknown};
        Air air{kNone}, air_of_grid{kNone};
    };
    [[nodiscard]] Accounts& accounts_of(std::size_t chamber) noexcept { return accounts_[chamber]; }

    // Whether the rock of a place has all the ochre or the soot that it can take (§4.1, M), so that a step need not
    // look it up to bring more
    enum class Crust : std::uint8_t { Ochre = 1u, Soot = 2u };
    [[nodiscard]] bool is_full(std::uint32_t place, Crust of) const noexcept {
        return (full_[place] & static_cast<std::uint8_t>(of)) != 0u;
    }
    void now_full(std::uint32_t place, Crust of) noexcept { full_[place] |= static_cast<std::uint8_t>(of); }
    void lost_crusts(ChunkCoord3D chunk) noexcept {
        if (const std::uint32_t place = this->of(chunk); place != kNowhere) full_[place] = 0u;
    }

    [[nodiscard]] std::size_t places() const noexcept { return chunks_.size(); }
    // Of a room, a roof or a node. Nowhere if there is none with this number.
    [[nodiscard]] std::uint32_t of_chamber(std::size_t i) const noexcept { return at(chambers_, i); }
    [[nodiscard]] std::uint32_t of_span(std::size_t i) const noexcept { return at(spans_, i); }
    [[nodiscard]] std::uint32_t of_node(std::size_t i) const noexcept { return at(nodes_, i); }
    [[nodiscard]] std::uint32_t of(ChunkCoord3D chunk) const noexcept;

    // Everything at one place, in the order of its list. An edge stands at the places of both its ends.
    [[nodiscard]] std::span<const std::uint32_t> chambers_at(std::uint32_t place) const noexcept {
        return chambers_at_.of(place);
    }
    [[nodiscard]] std::span<const std::uint32_t> spans_at(std::uint32_t place) const noexcept {
        return spans_at_.of(place);
    }
    [[nodiscard]] std::span<const std::uint32_t> edges_at(std::uint32_t place) const noexcept {
        return edges_at_.of(place);
    }
    // The places of both ends of each passage, and of each way of water and air. An end that is at none has the number
    // places().
    using Ends = std::array<std::uint32_t, 2>;
    [[nodiscard]] std::span<const Ends> places_of_edges() const noexcept { return edge_places_; }
    [[nodiscard]] std::span<const Ends> places_of_conduits() const noexcept { return conduit_places_; }
    // The sluice gate between the places of each passage, by its number among the ways of water: the last of more than
    // one. Nowhere if there is none.
    [[nodiscard]] std::span<const std::uint32_t> gates_of_edges() const noexcept { return gate_of_edge_; }
    // The ways of water and air that begin or end in a room, in the order of their list
    [[nodiscard]] std::span<const std::uint32_t> conduits_of(std::uint32_t chamber) const noexcept {
        return conduits_of_.of(chamber);
    }

private:
    struct Groups {
        std::vector<std::uint32_t> first, members;

        [[nodiscard]] std::span<const std::uint32_t> of(std::uint32_t place) const noexcept {
            if (place >= first.size() - 1u) return {};
            return std::span(members).subspan(first[place], first[place + 1u] - first[place]);
        }
    };
    [[nodiscard]] static std::uint32_t at(const std::vector<std::uint32_t>& of, std::size_t i) noexcept {
        return i < of.size() ? of[i] : kNowhere;
    }
    void make(const World& w);
    std::uint32_t number(ChunkCoord3D chunk);

    std::vector<ChunkCoord3D> chunks_;
    std::vector<std::uint32_t> slots_; // An open-addressed table: one more than the number of the place
    std::vector<std::uint8_t> full_;   // Of each place, which crusts
    std::vector<std::uint32_t> chambers_, spans_, nodes_;
    std::vector<StableId> ids_;                           // Of the rooms
    std::vector<std::uint64_t> edge_ends_, conduit_ends_; // Both nodes of each edge, both rooms of each conduit
    std::vector<std::uint8_t> sluice_;                    // Of each conduit, whether it is a sluice gate
    std::vector<Ends> edge_places_, conduit_places_;
    std::vector<std::uint32_t> gate_of_edge_;
    std::vector<Accounts> accounts_;
    std::uint64_t numbering_{0u};    // That of the gate when the accounts were asked for
    const World* held_for_{nullptr}; // A copy of the world that is made meanwhile looks for itself
    Groups chambers_at_{{0u}, {}}, spans_at_{{0u}, {}}, edges_at_{{0u}, {}}, conduits_of_{{0u}, {}};
};

} // namespace islwe::world
