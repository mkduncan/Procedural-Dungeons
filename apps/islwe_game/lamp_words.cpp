#include "lamp_words.hpp"

#include "game_settings.hpp"
#include "infinite_world.hpp"

namespace islwe::game {

std::string lamp_in_words(LampTold& told, float oil, bool carries_fungi, const config::InputBindings& bind) {
    const float left = runtime::lamp_minutes_left(oil);
    const int now =
        left <= 0.0f ? 0 : (left <= runtime::kLampLastMinutes ? 3 : (left <= runtime::kLampLowMinutes ? 15 : 60));
    if (left > told.left + 1.0f) told.minutes = now; // There is more again, be it only for some minutes
    told.left = left;
    if (now >= told.minutes) return {};
    told.minutes = now;
    const std::string more = carries_fungi
                                 ? "Press [" + format_vk_label(bind.key_craft_2) + "] to make oil"
                                 : "Glowing fungi give oil: take them with [" + format_vk_label(bind.key_interact) +
                                       "], then press [" + format_vk_label(bind.key_craft_2) + "]";
    if (now == 15) return "[LAMP] The flame gets smaller: oil for 15 minutes. " + more;
    if (now == 3) return "[LAMP] The flame is small: oil for 3 minutes. " + more;
    if (!told.of_the_dark) {
        told.of_the_dark = true;
        told.help_s = 30.0f;
    }
    return "[LAMP] The oil is used up. " + more;
}

std::string dark_help_title() {
    return "THE LAMP IS OUT, BUT YOU ARE NOT STUCK";
}

std::string dark_help_words(const config::InputBindings& bind) {
    const auto key = [](std::uint8_t k) { return "[" + format_vk_label(k) + "] "; };
    return key(bind.key_flare) + "throws a flare | " + key(bind.key_hammer) + "strikes sparks from rock | " +
           key(bind.key_beacon) + "shows the way to your waystone";
}

} // namespace islwe::game
