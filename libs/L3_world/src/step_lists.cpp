#include "islwe/world/step_lists.hpp"

#include "islwe/world/channels.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace islwe::world {

namespace {

[[nodiscard]] std::size_t hash_of(ChunkCoord3D c) noexcept {
    std::uint64_t h = static_cast<std::uint64_t>(c.x) * 0x9E3779B97F4A7C15ull;
    h = (h ^ (h >> 32u) ^ static_cast<std::uint64_t>(c.y)) * 0xBF58476D1CE4E5B9ull;
    h = (h ^ (h >> 32u) ^ static_cast<std::uint64_t>(c.z)) * 0x94D049BB133111EBull;
    return static_cast<std::size_t>(h ^ (h >> 32u));
}

[[nodiscard]] std::uint64_t ends_of(const TopologyEdge& e) noexcept {
    return (static_cast<std::uint64_t>(e.from) << 32u) | e.to;
}
[[nodiscard]] std::uint64_t ends_of_conduit(const HydroConduitEdge& e) noexcept {
    return (static_cast<std::uint64_t>(e.node_a) << 32u) | e.node_b;
}
[[nodiscard]] bool is_sluice(const HydroConduitEdge& e) noexcept {
    return e.model == HydraulicEdgeModelId::SluiceGate;
}

} // namespace

std::uint32_t StepLists::of(ChunkCoord3D chunk) const noexcept {
    if (slots_.empty()) return kNowhere;
    const std::size_t mask = slots_.size() - 1u;
    for (std::size_t i = hash_of(chunk) & mask; slots_[i] != 0u; i = (i + 1u) & mask)
        if (chunks_[slots_[i] - 1u] == chunk) return slots_[i] - 1u;
    return kNowhere;
}

std::uint32_t StepLists::number(ChunkCoord3D chunk) {
    if (const std::uint32_t known = of(chunk); known != kNowhere) return known;
    chunks_.push_back(chunk);
    const auto put = [&](std::uint32_t place) {
        const std::size_t mask = slots_.size() - 1u;
        std::size_t i = hash_of(chunks_[place]) & mask;
        while (slots_[i] != 0u)
            i = (i + 1u) & mask;
        slots_[i] = place + 1u;
    };
    if (slots_.size() < chunks_.size() * 2u) {
        slots_.assign(std::max<std::size_t>(256u, slots_.size() * 2u), 0u);
        for (std::uint32_t place = 0; place < chunks_.size(); ++place)
            put(place);
    } else {
        put(static_cast<std::uint32_t>(chunks_.size() - 1u));
    }
    return static_cast<std::uint32_t>(chunks_.size() - 1u);
}

bool StepLists::fits(const World& w) const noexcept {
    // Nearly always they do, so that it is quickest to go through all without asking after each.
    const auto same = [](std::size_t n, std::size_t known, auto&& differ) {
        if (n != known) return false;
        std::uint64_t any = 0u;
        for (std::size_t i = 0; i < known; ++i)
            any |= differ(i);
        return any == 0u;
    };
    const auto apart = [&](ChunkCoord3D c, std::uint32_t place) noexcept {
        const ChunkCoord3D& at = chunks_[place];
        return static_cast<std::uint64_t>((c.x ^ at.x) | (c.y ^ at.y) | (c.z ^ at.z));
    };
    const auto& rooms = w.Hcal.chambers;
    const auto& ways = w.Hcal.conduits;
    return same(rooms.size(), chambers_.size(),
                [&](std::size_t i) {
                    const StableId id = rooms[i].id;
                    return apart(rooms[i].chunk, chambers_[i]) | (id.hi ^ ids_[i].hi) | (id.lo ^ ids_[i].lo);
                }) &&
           same(w.Rho.spans.size(), spans_.size(),
                [&](std::size_t i) { return apart(w.Rho.spans[i].chunk, spans_[i]); }) &&
           same(w.Gamma.nodes.size(), nodes_.size(),
                [&](std::size_t i) { return apart(w.Gamma.nodes[i].chunk, nodes_[i]); }) &&
           same(w.Gamma.edges.size(), edge_ends_.size(),
                [&](std::size_t i) { return ends_of(w.Gamma.edges[i]) ^ edge_ends_[i]; }) &&
           same(ways.size(), conduit_ends_.size(), [&](std::size_t i) {
               return (ends_of_conduit(ways[i]) ^ conduit_ends_[i]) |
                      (static_cast<std::uint64_t>(is_sluice(ways[i])) ^ sluice_[i]);
           });
}

StepLists::Held::Held(World& w) : lists_(*w.lists) {
    lists_.look(w);
    lists_.held_for_ = &w;
}
StepLists::Held::~Held() {
    lists_.held_for_ = nullptr;
}

void StepLists::look(const World& w) {
    if (held_for_ == &w) return;
    if (!fits(w)) make(w);
    if (numbering_ == w.flux_gate.numbering()) return;
    std::ranges::fill(accounts_, Accounts{});
    numbering_ = w.flux_gate.numbering();
}

void StepLists::make(const World& w) {
    const auto place_all = [&](const auto& list, std::vector<std::uint32_t>& places) {
        places.clear();
        for (const auto& e : list)
            places.push_back(number(e.chunk));
    };
    place_all(w.Hcal.chambers, chambers_);
    ids_.clear();
    for (const HydroChamberNode& ch : w.Hcal.chambers)
        ids_.push_back(ch.id);
    place_all(w.Rho.spans, spans_);
    place_all(w.Gamma.nodes, nodes_);
    edge_ends_.clear();
    for (const TopologyEdge& e : w.Gamma.edges)
        edge_ends_.push_back(ends_of(e));
    conduit_ends_.clear();
    sluice_.clear();
    for (const HydroConduitEdge& e : w.Hcal.conduits) {
        conduit_ends_.push_back(ends_of_conduit(e));
        sluice_.push_back(is_sluice(e));
    }

    const auto group = [](std::size_t groups, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& pairs) {
        Groups g;
        g.first.assign(groups + 1u, 0u);
        for (const auto& [place, member] : pairs)
            ++g.first[place + 1u];
        for (std::size_t i = 1; i < g.first.size(); ++i)
            g.first[i] += g.first[i - 1u];
        g.members.resize(pairs.size());
        std::vector<std::uint32_t> next(g.first.begin(), g.first.end() - 1);
        for (const auto& [place, member] : pairs)
            g.members[next[place]++] = member;
        return g;
    };
    const auto numbered = [](const std::vector<std::uint32_t>& places) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;
        pairs.reserve(places.size());
        for (std::uint32_t i = 0; i < places.size(); ++i)
            pairs.emplace_back(places[i], i);
        return pairs;
    };
    chambers_at_ = group(places(), numbered(chambers_));
    spans_at_ = group(places(), numbered(spans_));
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ends;
    for (std::uint32_t i = 0; i < w.Gamma.edges.size(); ++i) {
        const std::uint32_t a = of_node(w.Gamma.edges[i].from), b = of_node(w.Gamma.edges[i].to);
        if (a != kNowhere) ends.emplace_back(a, i);
        if (b != kNowhere && b != a) ends.emplace_back(b, i);
    }
    edges_at_ = group(places(), ends);
    ends.clear();
    for (std::uint32_t i = 0; i < w.Hcal.conduits.size(); ++i) {
        const HydroConduitEdge& e = w.Hcal.conduits[i];
        if (e.node_a < chambers_.size()) ends.emplace_back(e.node_a, i);
        if (e.node_b < chambers_.size() && e.node_b != e.node_a) ends.emplace_back(e.node_b, i);
    }
    conduits_of_ = group(chambers_.size(), ends);
    const auto places_of = [&](const std::vector<std::uint64_t>& both, const std::vector<std::uint32_t>& of) {
        const auto place = [&](std::uint64_t i) { return std::min(at(of, i), static_cast<std::uint32_t>(places())); };
        std::vector<Ends> all;
        all.reserve(both.size());
        for (const std::uint64_t e : both)
            all.push_back(Ends{place(e >> 32u), place(e & 0xFFFFFFFFull)});
        return all;
    };
    edge_places_ = places_of(edge_ends_, nodes_);
    conduit_places_ = places_of(conduit_ends_, chambers_);
    const auto both = [](Ends e) { return std::pair(std::min(e[0], e[1]), std::max(e[0], e[1])); };
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> gates;
    for (std::uint32_t i = 0; i < sluice_.size(); ++i)
        if (const Ends e = conduit_places_[i]; sluice_[i] != 0u && std::max(e[0], e[1]) < places())
            gates.insert_or_assign(both(e), i);
    gate_of_edge_.clear();
    for (const Ends e : edge_places_) {
        const auto it = gates.find(both(e));
        gate_of_edge_.push_back(it == gates.end() ? kNowhere : it->second);
    }
    accounts_.assign(chambers_.size(), Accounts{});
    full_.resize(places(), 0u);
}

} // namespace islwe::world
