#pragma once

#include "game_hud.hpp"
#include "infinite_world.hpp"
#include "islwe/render/renderer.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

// `--light-tour`: goes to places of a world, looks at them without lamp and without text, and measures the light before
// exposure and tone curve: where no light reaches, behind rock, from both sides of a border between two chunks, and
// while nothing moves.
namespace islwe::game {

// Which of the lights in a picture come from something that one can see shine. It looks at what is drawn, not at a
// list.
class ThingsThatShine {
public:
    struct Found {
        std::int64_t looked_at{0};                 // Lights in view: nothing else has to be drawn
        std::vector<std::array<float, 3>> without; // With nothing bright within 1.5 m, from the player's chunk
    };
    [[nodiscard]] Found lights_without(const render::RenderFrameDesc& frame,
                                       const runtime::InfiniteWorldStreamer& streamer);

private:
    struct Bright {
        std::weak_ptr<const runtime::ChunkMeshEntry> mesh; // Whose memory the measurement must not hold on to
        std::vector<std::array<float, 3>> at;              // In metres from the corner of its chunk
    };
    std::map<ChunkCoord3D, Bright> of_rock_;
};

// A fault, put in on purpose: a light in the air before the eye
void put_light_before_eye(render::RenderFrameDesc& frame, const std::array<float, 3>& look);

struct LightTour {
    std::filesystem::path out_dir{"light"};
    std::size_t places_of_a_kind{10};
    bool put_light_in{false};
    float aspect{16.0f / 9.0f};
    std::string_view tier;
    // Gathers what the player would see of it, looking there, as in play
    std::function<void(float time_s, std::array<float, 3> look, render::RenderFrameDesc& frame)> gather;
};

// Writes light.json and the pictures. Returns what the program ends with.
[[nodiscard]] int run_light_tour(const LightTour& tour, const world::World& w, render::VulkanRenderer& vk,
                                 runtime::InfiniteWorldStreamer& streamer, PlayState& st);

} // namespace islwe::game
