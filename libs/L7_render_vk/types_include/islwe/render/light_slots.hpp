#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Each light of the world has a place in one depth image, where the rock around it is drawn on six sides, so that its
// light stops there. This is the book about those places: who has which, and whose sides have to be drawn again.
namespace islwe::render {

inline constexpr std::size_t kMaxSceneLights = 128;
inline constexpr std::uint32_t kLightSides = 6u;
inline constexpr std::uint32_t kLightFieldsAcross =
    8u; // Fields of 3 x 2 sides, as light_gets_to() in presentation.frag
inline constexpr std::uint32_t kLightSidesAcross = kLightFieldsAcross * 3u;
inline constexpr std::uint32_t kLightSidesDown = static_cast<std::uint32_t>(kMaxSceneLights) / kLightFieldsAcross * 2u;
inline constexpr float kPictureChunkM = 32.768f;

struct Box3 {
    std::array<float, 3> lo{}, hi{};

    [[nodiscard]] bool near_to(const std::array<float, 3>& at, float within) const noexcept {
        float d2 = 0.0f;
        for (std::size_t k = 0; k < 3u; ++k) {
            const float d = std::max({lo[k] - at[k], at[k] - hi[k], 0.0f});
            d2 += d * d;
        }
        return d2 <= within * within;
    }
};

// Rock that a picture brings along among its own triangles: the fine piece around a player who digs
struct RockInPicture {
    std::uint32_t first_index{0}, index_count{0};
    Box3 box{};
    std::uint64_t state{0}; // Another number when it is another piece, or the rock has changed
};

// Whether a box reaches into what one side of a light sees: +x, -x, +y, -y, +z, -z, each a quarter turn wide
[[nodiscard]] inline bool box_on_side(const Box3& box, const std::array<float, 3>& at, std::uint32_t side) noexcept {
    const std::size_t k = side / 2u;
    const bool plus = side % 2u == 0u;
    const float forward = plus ? box.hi[k] - at[k] : at[k] - box.lo[k];
    if (forward <= 0.0f) return false;
    for (const std::size_t other : {(k + 1u) % 3u, (k + 2u) % 3u}) {
        if (box.lo[other] - at[other] > forward || at[other] - box.hi[other] > forward) return false;
    }
    return true;
}

// What the book needs to know of a light in this picture
struct LightAsks {
    std::uint64_t id{0}; // The same from picture to picture
    std::array<float, 3> at_m{};
    float reach_m{0.0f};
    std::uint64_t surroundings{0}; // Another number when what stands around it is another
    bool in_view{true};            // Its light may fall on something in the picture
};

class LightSlots {
public:
    static constexpr float kComesUp = 0.1f; // In each picture
    // Farther than this from where its sides were drawn, they are drawn again.
    static constexpr float kMovesM = 0.06f;

    struct Slot {
        std::uint64_t id{0};
        std::array<std::int64_t, 3> origin{}; // Of the picture in which its sides were drawn, in chunks
        std::array<float, 3> from_m{};        // Where the light was then
        float reach_m{0.0f};
        std::uint64_t surroundings{0};
        bool held{false};
        bool drawn{false};
        float share{0.0f}; // So much of its light is in the picture: one that had to wait comes up by and by
        std::uint64_t last_asked{0};
        std::uint64_t waits_since{0};
    };

    // Gives each light a slot, and says which of them to draw in this picture: at most `budget`, or with 0 all that are
    // in view. First those that have nothing yet, because until then the light itself is not in the picture.
    std::vector<std::size_t> ask(std::span<const LightAsks> lights, const std::array<std::int64_t, 3>& origin,
                                 const std::array<float, 3>& eye, std::size_t budget) {
        ++picture_;
        of_light_.assign(lights.size(), kMaxSceneLights);
        const std::size_t n = std::min(lights.size(), kMaxSceneLights);
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t s = 0; s < slots_.size(); ++s) {
                if (!slots_[s].held || slots_[s].id != lights[i].id || slots_[s].last_asked == picture_) continue;
                take(i, s);
                break;
            }
        }
        for (std::size_t i = 0; i < n; ++i) {
            if (of_light_[i] != kMaxSceneLights) continue;
            std::size_t best = 0;
            for (std::size_t s = 1; s < slots_.size(); ++s)
                if (age_of(s) > age_of(best)) best = s;
            slots_[best] = Slot{};
            slots_[best].id = lights[i].id;
            slots_[best].held = true;
            take(i, best);
        }
        struct Wish {
            std::size_t slot, light;
            bool new_one;
            float weight;
        };
        std::vector<Wish> wishes;
        for (std::size_t i = 0; i < n; ++i) {
            const LightAsks& l = lights[i];
            Slot& s = slots_[of_light_[i]];
            if (s.drawn) s.share = l.in_view ? std::min(s.share + kComesUp, 1.0f) : 1.0f;
            const auto from = from_now(of_light_[i], origin);
            const float moved = length({l.at_m[0] - from[0], l.at_m[1] - from[1], l.at_m[2] - from[2]});
            if (s.drawn && s.surroundings == l.surroundings && moved <= kMovesM &&
                std::fabs(s.reach_m - l.reach_m) <= 0.01f * l.reach_m) {
                s.waits_since = 0;
                continue;
            }
            if (s.waits_since == 0) s.waits_since = picture_;
            const float away = length({l.at_m[0] - eye[0], l.at_m[1] - eye[1], l.at_m[2] - eye[2]});
            const float waited = static_cast<float>(picture_ - s.waits_since + 1u);
            if (budget == 0u && !l.in_view) continue;
            wishes.push_back(
                {of_light_[i], i, !s.drawn && l.in_view, (l.in_view ? 4.0f : 1.0f) * waited / (2.0f + away)});
        }
        std::stable_sort(wishes.begin(), wishes.end(), [](const Wish& a, const Wish& b) {
            return a.new_one != b.new_one ? a.new_one : a.weight > b.weight;
        });
        waiting_ = wishes.size();
        if (budget != 0u && wishes.size() > budget) wishes.resize(budget);
        waiting_ -= wishes.size();
        std::vector<std::size_t> draw;
        for (const Wish& w : wishes) {
            const LightAsks& l = lights[w.light];
            Slot& s = slots_[w.slot];
            s.origin = origin;
            s.from_m = l.at_m;
            s.reach_m = l.reach_m;
            s.surroundings = l.surroundings;
            if (!s.drawn) s.share = budget != 0u && l.in_view ? kComesUp : 1.0f;
            s.drawn = true;
            s.waits_since = 0;
            draw.push_back(w.slot);
        }
        return draw;
    }

    // The slot of the light `i` of the last question, or kMaxSceneLights
    [[nodiscard]] std::size_t slot_of(std::size_t i) const noexcept {
        return i < of_light_.size() ? of_light_[i] : kMaxSceneLights;
    }
    [[nodiscard]] const Slot& slot(std::size_t s) const noexcept { return slots_[s]; }
    // Where the light was when its sides were drawn, seen from the origin of this picture
    [[nodiscard]] std::array<float, 3> from_now(std::size_t s,
                                                const std::array<std::int64_t, 3>& origin) const noexcept {
        std::array<float, 3> out = slots_[s].from_m;
        for (std::size_t k = 0; k < 3u; ++k)
            out[k] += static_cast<float>(slots_[s].origin[k] - origin[k]) * kPictureChunkM;
        return out;
    }
    [[nodiscard]] std::size_t waiting() const noexcept { return waiting_; }
    void forget() { slots_.assign(kMaxSceneLights, {}); }

private:
    static float length(const std::array<float, 3>& v) noexcept {
        return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    }
    void take(std::size_t light, std::size_t slot) {
        of_light_[light] = slot;
        slots_[slot].last_asked = picture_;
    }
    [[nodiscard]] std::uint64_t age_of(std::size_t s) const noexcept {
        return slots_[s].held ? picture_ - slots_[s].last_asked : picture_ + 1u;
    }

    std::vector<Slot> slots_ = std::vector<Slot>(kMaxSceneLights);
    std::vector<std::size_t> of_light_;
    std::uint64_t picture_{0};
    std::size_t waiting_{0};
};

} // namespace islwe::render
