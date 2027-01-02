#pragma once

#include "islwe/core/spatial.hpp"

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
    [[nodiscard]] bool fits(const World& w) const noexcept;
    std::uint32_t number(ChunkCoord3D chunk);

    std::vector<ChunkCoord3D> chunks_;
    std::vector<std::uint32_t> slots_; // An open-addressed table: one more than the number of the place
    std::vector<std::uint32_t> chambers_, spans_, nodes_;
    std::vector<std::uint64_t> edge_ends_, conduit_ends_; // Both nodes of each edge, both rooms of each conduit
    Groups chambers_at_{{0u}, {}}, spans_at_{{0u}, {}}, edges_at_{{0u}, {}}, conduits_of_{{0u}, {}};
};

} // namespace islwe::world
