#include "air_words.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace islwe::game {
namespace {

constexpr std::array<const char*, 20> kSmall{
    "zero", "one",    "two",    "three",    "four",     "five",    "six",     "seven",     "eight",    "nine",
    "ten",  "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"};
constexpr std::array<const char*, 10> kTens{"",      "",      "twenty",  "thirty", "forty",
                                            "fifty", "sixty", "seventy", "eighty", "ninety"};

// "six point four percent"
std::string percent(std::int32_t permille) {
    const auto whole = static_cast<std::size_t>(std::clamp(permille, 0, 999) / 10);
    const auto tenth = static_cast<std::size_t>(std::clamp(permille, 0, 999) % 10);
    std::string words = whole < 20u ? kSmall[whole] : kTens[whole / 10u];
    if (whole >= 20u && whole % 10u != 0u) words += std::string(" ") + kSmall[whole % 10u];
    if (tenth != 0u) words += std::string(" point ") + kSmall[tenth];
    return words + " percent";
}

} // namespace

std::string air_in_words(const simulation::SafetyLampReading& air) {
    if (air.explosive_envelope)
        return "Firedamp: " + percent(air.ch4_permille) + " methane. A flame or a spark sets it off.";
    if (air.flame_extinguished)
        return "Chokedamp: " + percent(air.o2_permille) + " oxygen, " + percent(air.co2_permille) +
               " carbon dioxide. No flame burns in it" +
               (air.o2_permille < 100 ? ", and you suffocate." : ". Below ten percent oxygen you suffocate.");
    if (air.ch4_permille > 150)
        return "Firedamp: " + percent(air.ch4_permille) +
               " methane, too much to burn. Where it meets better air, it does.";
    if (air.ch4_permille >= 10)
        return "Thin firedamp: " + percent(air.ch4_permille) +
               " methane. It does not burn yet. It gathers under the roof.";
    if (air.flame_dim_red)
        return "Stale air: " + percent(air.o2_permille) + " oxygen. The flame burns low. Do not stay.";
    return "Good air: " + percent(air.o2_permille) + " oxygen. The flame burns steady.";
}

} // namespace islwe::game
