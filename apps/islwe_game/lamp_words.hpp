#pragma once

#include "islwe/config/config.hpp"

#include <string>

namespace islwe::game {

// What was said about the oil of the lamp so far
struct LampTold {
    int minutes{60};         // That it lasts no longer than this
    float left{60.0f};       // For how many minutes there was oil then
    bool of_the_dark{false}; // What one can do without a lamp: once
    float help_s{0.0f};      // So long the card with that is still there
};

// What the game says when oil runs low: at a quarter of an hour, at three minutes, and when there is none. Each once on
// the way down, and again after there was more. Empty when there is nothing new to say.
[[nodiscard]] std::string lamp_in_words(LampTold& told, float oil, bool carries_fungi,
                                        const config::InputBindings& bind);

// The two lines of the card that says what to do in the dark
[[nodiscard]] std::string dark_help_title();
[[nodiscard]] std::string dark_help_words(const config::InputBindings& bind);

} // namespace islwe::game
