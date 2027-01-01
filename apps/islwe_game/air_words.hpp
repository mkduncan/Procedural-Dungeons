#pragma once

#include "islwe/simulation/hydro_gas_fire.hpp"

#include <string>

namespace islwe::game {

// What is in the air, how much of it, and what it does, as the voice says it and the caption shows it (§9.2)
[[nodiscard]] std::string air_in_words(const simulation::SafetyLampReading& air);

} // namespace islwe::game
