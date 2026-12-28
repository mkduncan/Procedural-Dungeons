#include "islwe/navigation/navigation.hpp"

namespace islwe::navigation {

std::int64_t SparseVolumeTree::sample(GridCell cell) {
    constexpr std::int64_t kRootCells = std::int64_t{1} << kRootLevel;
    const GridCell root{floor_div(cell.x, kRootCells), floor_div(cell.y, kRootCells), floor_div(cell.z, kRootCells)};
    std::size_t at = 0u;
    if (has_last_root_ && root == last_root_) {
        at = static_cast<std::size_t>(last_root_idx_);
    } else {
        const auto [it, added] = roots_.try_emplace(root, static_cast<std::int32_t>(nodes_.size()));
        if (added) nodes_.push_back(Node{});
        has_last_root_ = true;
        last_root_ = root;
        last_root_idx_ = it->second;
        at = static_cast<std::size_t>(it->second);
    }
    for (int level = kRootLevel;; --level) {
        if (nodes_[at].state == Node::State::Known) return nodes_[at].value;
        const std::int64_t extent_mm = kCellMm << level;
        if (nodes_[at].state == Node::State::Unknown) {
            if (level == 0 || (level <= kMaxUniformLevel && steepness_ > 0)) {
                auto middle = [&](std::int64_t c) { return ((c >> level) * extent_mm) + (extent_mm / 2); };
                const std::int64_t d = distance_mm_(Vec3Mm{middle(cell.x), middle(cell.y), middle(cell.z)});
                ++samples_;
                // Half the diagonal of the block, rounded up: sqrt(3) / 2 < 887 / 1024
                const std::int64_t reach = (level == 0) ? 0 : (steepness_ * ((extent_mm * 887) / 1024 + 1));
                if (level == 0 || d - reach > kOpenMm || d + reach <= kSolidMm) {
                    nodes_[at].state = Node::State::Known;
                    nodes_[at].value = (d > 0) ? (d - reach) : (d + reach);
                    return nodes_[at].value;
                }
            }
            nodes_[at].state = Node::State::Split;
            nodes_[at].children = static_cast<std::int32_t>(nodes_.size());
            nodes_.resize(nodes_.size() + 8u);
        }
        const int bit = level - 1;
        const std::int64_t child = ((cell.x >> bit) & 1) | (((cell.y >> bit) & 1) << 1) | (((cell.z >> bit) & 1) << 2);
        at = static_cast<std::size_t>(nodes_[at].children + child);
    }
}

} // namespace islwe::navigation
