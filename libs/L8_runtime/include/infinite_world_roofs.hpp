#pragma once

#include "infinite_world.hpp"

#include <array>
#include <functional>
#include <vector>

namespace islwe::runtime::detail {

// What holds up the weak roof of a room in worlds of 3.7.0 and later (§6.3, §9.3): ChunkPlan::roof_care says what it
// is and where. Rock Mechanics gives the span the same support when the room joins the world.

// How wide rock may stand at (x, z) without coming into a way, a shaft, a stair, the frames of a mine or a crystal
[[nodiscard]] float room_for_care_m(const ChunkPlan& p, float x, float z) noexcept;

// The pillar, or the heap of an old fall, as solid rock of the room. Empty when there is neither.
[[nodiscard]] std::vector<SdfCapsule3f> roof_care_capsules(const ChunkPlan& plan);

// The next place to (lx, lz) in the room where something `radius_m` wide stands beside the pillar or the heap, and
// not where `taken` says that something else is, unless there is no other
[[nodiscard]] std::array<float, 2> beside_roof_care(const ChunkPlan& plan, float lx, float lz, float radius_m,
                                                    const std::function<bool(float, float)>& taken = {});

} // namespace islwe::runtime::detail
