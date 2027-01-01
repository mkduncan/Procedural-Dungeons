#pragma once

#include "infinite_world.hpp"

#include "islwe/simulation/hydro_gas_fire.hpp"

#include <string>

namespace islwe::game {

// What is in the air, how much of it, and what it does, as the voice says it and the caption shows it (§9.2)
[[nodiscard]] std::string air_in_words(const simulation::SafetyLampReading& air);

// The same about the air at the head of somebody who stands there, and about firedamp under the roof above
[[nodiscard]] std::string air_around_in_words(runtime::InfiniteWorldStreamer& st,
                                              const simulation::SafetyLampReading& at_head, float lx, float ly,
                                              float lz);

} // namespace islwe::game
