#include "census.hpp"

#include "infinite_world.hpp"
#include "islwe/generation/speleogenesis.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

// It looks at the rock, not at the plans that should lead to it: cells of 1.024 m, and of 0.512 m upwards.
namespace islwe::tools {
namespace {

using runtime::RockCells;

constexpr int kAcross = RockCells::kAcross, kUp = RockCells::kUp;
constexpr float kCellM = 1.024f, kCellUpM = 0.512f;
constexpr int kRoomCells = 3;    // 1.5 m of room make a floor
constexpr float kStepM = 0.80f;  // So much higher or lower can the next metre be
constexpr int kChamberCells = 6; // A chamber has room for a circle of 12 m across
constexpr float kBlockM = 32.768f;
constexpr float kNever = -1.0f; // How long a way is that there is not

struct Floor {
    int x{0}, z{0}, y{0}; // The first open cell above it
    float height_m{0.0f}; // From the lower edge of the part
    float degrees{0.0f};  // How steep the rock is there; kNever where two blocks meet in it
    bool chamber{false};
};

class Part {
public:
    Part(runtime::InfiniteWorldStreamer& streamer, const CensusPart& part)
        : part_(part),
          low_{part.middle.x - part.across / 2, part.middle.y - part.up / 2, part.middle.z - part.across / 2},
          nx_(static_cast<int>(part.across) * kAcross), ny_(static_cast<int>(part.up) * kUp),
          open_(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(nx_) * static_cast<std::size_t>(ny_)) {
        for (std::int64_t cy = 0; cy < part.up; ++cy)
            for (std::int64_t cz = 0; cz < part.across; ++cz)
                for (std::int64_t cx = 0; cx < part.across; ++cx)
                    take(streamer, cx, cy, cz);
        find_floors();
        find_chambers();
    }

    [[nodiscard]] JsonValue report() const;
    // How much of the floor no light reaches, by what is drawn there
    [[nodiscard]] JsonValue light(runtime::InfiniteWorldStreamer& streamer) const;

private:
    [[nodiscard]] std::size_t cell(int x, int y, int z) const noexcept {
        return (static_cast<std::size_t>(y) * static_cast<std::size_t>(nx_) + static_cast<std::size_t>(z)) *
                   static_cast<std::size_t>(nx_) +
               static_cast<std::size_t>(x);
    }
    [[nodiscard]] bool is_open(int x, int y, int z) const noexcept {
        return x >= 0 && z >= 0 && y >= 0 && x < nx_ && z < nx_ && y < ny_ && open_[cell(x, y, z)] != 0u;
    }
    [[nodiscard]] std::size_t column(int x, int z) const noexcept {
        return static_cast<std::size_t>(z) * static_cast<std::size_t>(nx_) + static_cast<std::size_t>(x);
    }

    void take(runtime::InfiniteWorldStreamer& streamer, std::int64_t cx, std::int64_t cy, std::int64_t cz);
    void find_floors();
    void find_chambers();
    template <typename F> void each_next(std::size_t floor, F&& f) const;
    [[nodiscard]] std::vector<std::size_t> walk_from(const std::vector<std::size_t>& starts, bool through_chambers,
                                                     std::vector<float>& way_to) const;
    [[nodiscard]] float longest_way_without_chamber() const;

    CensusPart part_;
    ChunkCoord3D low_{};
    int nx_{0}, ny_{0};
    std::vector<std::uint8_t> open_;
    std::int64_t open_cells_{0}, wet_cells_{0}, solid_blocks_{0}, blocks_{0};
    std::vector<Floor> floors_;
    std::vector<std::uint32_t> first_floor_; // By column, and the number of all
    struct Surface {
        float up{0.0f}; // In cells, from the middle of the open one
        float degrees{0.0f};
    };
    std::map<std::pair<std::size_t, int>, Surface> refined_; // Where rock ends below an open cell, by column and cell
};

void Part::take(runtime::InfiniteWorldStreamer& streamer, std::int64_t cx, std::int64_t cy, std::int64_t cz) {
    const RockCells rock = streamer.rock_cells({low_.x + cx, low_.y + cy, low_.z + cz});
    std::int64_t open_here = 0;
    for (int y = 0; y < kUp; ++y) {
        const bool wet = rock.water_ly_m && (static_cast<float>(y) + 0.5f) * kCellUpM < *rock.water_ly_m;
        for (int z = 0; z < kAcross; ++z)
            for (int x = 0; x < kAcross; ++x) {
                const float d = rock.at(x, y, z);
                if (d < 0.0f) continue;
                const int gx = static_cast<int>(cx) * kAcross + x, gz = static_cast<int>(cz) * kAcross + z;
                const int gy = static_cast<int>(cy) * kUp + y;
                open_[cell(gx, gy, gz)] = 1u;
                ++open_here;
                wet_cells_ += wet ? 1 : 0;
                if (y > 0 && rock.at(x, y - 1, z) < 0.0f) {
                    const float below = rock.at(x, y - 1, z), up = std::max(d - below, 1e-3f);
                    const int x0 = std::max(x - 1, 0), x1 = std::min(x + 1, kAcross - 1);
                    const int z0 = std::max(z - 1, 0), z1 = std::min(z + 1, kAcross - 1);
                    const float east =
                        (rock.at(x1, y, z) - rock.at(x0, y, z) + rock.at(x1, y - 1, z) - rock.at(x0, y - 1, z)) /
                        (2.0f * static_cast<float>(x1 - x0) * kCellM);
                    const float south =
                        (rock.at(x, y, z1) - rock.at(x, y, z0) + rock.at(x, y - 1, z1) - rock.at(x, y - 1, z0)) /
                        (2.0f * static_cast<float>(z1 - z0) * kCellM);
                    refined_[{column(gx, gz), gy}] = {-d / up,
                                                      std::atan2(std::hypot(east, south), up / kCellUpM) * 57.29578f};
                }
            }
    }
    ++blocks_;
    open_cells_ += open_here;
    solid_blocks_ += open_here == 0 ? 1 : 0;
}

void Part::find_floors() {
    first_floor_.assign(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(nx_) + 1u, 0u);
    for (int z = 0; z < nx_; ++z)
        for (int x = 0; x < nx_; ++x) {
            first_floor_[column(x, z)] = static_cast<std::uint32_t>(floors_.size());
            for (int y = 1; y + kRoomCells <= ny_; ++y) {
                if (is_open(x, y - 1, z)) continue;
                int room = 0;
                while (room < kRoomCells && is_open(x, y + room, z))
                    ++room;
                if (room < kRoomCells) continue;
                const auto fine = refined_.find({column(x, z), y});
                const Surface surface = fine == refined_.end() ? Surface{-0.5f, kNever} : fine->second;
                floors_.push_back(
                    {x, z, y, (static_cast<float>(y) + 0.5f + surface.up) * kCellUpM, surface.degrees, false});
            }
        }
    first_floor_.back() = static_cast<std::uint32_t>(floors_.size());
}

void Part::find_chambers() {
    std::vector<std::size_t> middles;
    for (std::size_t i = 0; i < floors_.size(); ++i) {
        const auto& f = floors_[i];
        int cells = 0, open = 0;
        for (int dz = -kChamberCells; dz <= kChamberCells; ++dz)
            for (int dx = -kChamberCells; dx <= kChamberCells; ++dx) {
                if (dx * dx + dz * dz > kChamberCells * kChamberCells) continue;
                ++cells;
                // Between 1 m and 3 m above the middle, as its floor can rise to the sides
                bool here = false;
                for (int dy = 2; dy < 6 && !here; ++dy)
                    here = is_open(f.x + dx, f.y + dy, f.z + dz);
                open += here ? 1 : 0;
            }
        if (open * 10 >= cells * 9) middles.push_back(i); // A pillar does not make two passages of a hall
    }
    for (const std::size_t i : middles) {
        const Floor middle = floors_[i];
        for (int dz = -kChamberCells; dz <= kChamberCells; ++dz)
            for (int dx = -kChamberCells; dx <= kChamberCells; ++dx) {
                const int x = middle.x + dx, z = middle.z + dz;
                if (dx * dx + dz * dz > kChamberCells * kChamberCells || x < 0 || z < 0 || x >= nx_ || z >= nx_)
                    continue;
                for (std::uint32_t k = first_floor_[column(x, z)]; k < first_floor_[column(x, z) + 1u]; ++k)
                    if (std::abs(floors_[k].height_m - middle.height_m) < 4.0f) floors_[k].chamber = true;
            }
    }
}

// The floors beside a floor that one can step to
template <typename F> void Part::each_next(std::size_t floor, F&& f) const {
    const auto& here = floors_[floor];
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            const int x = here.x + dx, z = here.z + dz;
            if ((dx == 0 && dz == 0) || x < 0 || z < 0 || x >= nx_ || z >= nx_) continue;
            const float flat = dx != 0 && dz != 0 ? kCellM * 1.4142f : kCellM;
            for (std::uint32_t k = first_floor_[column(x, z)]; k < first_floor_[column(x, z) + 1u]; ++k) {
                const float up = floors_[k].height_m - here.height_m;
                if (std::fabs(up) <= kStepM * flat / kCellM) f(std::size_t{k}, std::hypot(flat, up));
            }
        }
}

// Walks from some floors to all that can be reached, and writes down how long each way is. Returns them, nearest first.
std::vector<std::size_t> Part::walk_from(const std::vector<std::size_t>& starts, bool through_chambers,
                                         std::vector<float>& way_to) const {
    using Entry = std::pair<float, std::size_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    std::vector<std::size_t> reached;
    for (const std::size_t s : starts) {
        way_to[s] = 0.0f;
        open.emplace(0.0f, s);
    }
    while (!open.empty()) {
        const auto [way, at] = open.top();
        open.pop();
        if (way > way_to[at]) continue;
        reached.push_back(at);
        each_next(at, [&](std::size_t next, float step) {
            if (!through_chambers && floors_[next].chamber) return;
            if (way_to[next] >= 0.0f && way_to[next] <= way + step) return;
            way_to[next] = way + step;
            open.emplace(way + step, next);
        });
    }
    return reached;
}

// Of the ways between places outside of chambers, each as short as it can be, the longest
float Part::longest_way_without_chamber() const {
    std::vector<float> way_to(floors_.size(), kNever);
    std::vector<std::uint8_t> done(floors_.size(), 0u);
    float longest = 0.0f;
    for (std::size_t i = 0; i < floors_.size(); ++i) {
        if (done[i] != 0u || floors_[i].chamber) continue;
        const auto around = walk_from({i}, false, way_to);
        for (const std::size_t r : around) {
            done[r] = 1u;
            way_to[r] = kNever;
        }
        if (around.size() < 5u) continue;
        const auto again = walk_from({around.back()}, false, way_to);
        longest = std::max(longest, way_to[again.back()]);
        for (const std::size_t r : again)
            way_to[r] = kNever;
    }
    return longest;
}

JsonValue Part::report() const {
    JsonValue j = JsonValue::object();
    const auto milli = [](double v) { return static_cast<std::int64_t>(std::llround(v * 1000.0)); };
    j["blocks"] = blocks_;
    j["solid_blocks"] = solid_blocks_;
    j["open_share_milli"] = milli(static_cast<double>(open_cells_) / static_cast<double>(open_.size()));
    j["under_water_share_milli"] =
        milli(static_cast<double>(wet_cells_) / static_cast<double>(std::max<std::int64_t>(open_cells_, 1)));

    // Heights of floors above the lower edge of their block, by quarters of a metre
    constexpr std::size_t kQuarters = 132;
    std::array<std::int64_t, kQuarters> heights{};
    std::array<std::int64_t, 5> slopes{}; // To 5, 15, 30, 45 degrees, and more
    std::int64_t in_chambers = 0;
    for (std::size_t i = 0; i < floors_.size(); ++i) {
        const float h = std::fmod(floors_[i].height_m, kBlockM);
        ++heights[std::min(static_cast<std::size_t>(h * 4.0f), kQuarters - 1u)];
        in_chambers += floors_[i].chamber ? 1 : 0;
        if (floors_[i].degrees < 0.0f) continue;
        constexpr std::array<float, 4> kTo{5.0f, 15.0f, 30.0f, 45.0f};
        ++slopes[static_cast<std::size_t>(std::ranges::lower_bound(kTo, floors_[i].degrees) - kTo.begin())];
    }
    // The metre and a half that holds more floor than any other
    std::int64_t most = 0;
    std::size_t at = 0;
    for (std::size_t q = 0; q < kQuarters; ++q) {
        std::int64_t n = 0;
        for (std::size_t k = 0; k < 6; ++k)
            n += heights[(q + k) % kQuarters];
        if (n > most) {
            most = n;
            at = q;
        }
    }
    const auto floors = static_cast<double>(std::max<std::size_t>(floors_.size(), 1u));
    j["floors"]["square_metres"] =
        static_cast<std::int64_t>(std::llround(static_cast<double>(floors_.size()) * 1.048576));
    j["floors"]["commonest_height_mm"] = static_cast<std::int64_t>(at) * 250 + 750;
    j["floors"]["share_there_milli"] = milli(static_cast<double>(most) / floors);
    j["floors"]["share_in_chambers_milli"] = milli(static_cast<double>(in_chambers) / floors);
    constexpr std::array<const char*, 5> kSlopes{"to_05", "to_15", "to_30", "to_45", "steeper"};
    const auto with_slope =
        static_cast<double>(std::max<std::int64_t>(std::accumulate(slopes.begin(), slopes.end(), std::int64_t{0}), 1));
    for (std::size_t i = 0; i < slopes.size(); ++i)
        j["slopes_milli"][kSlopes[i]] = milli(static_cast<double>(slopes[i]) / with_slope);
    j["longest_way_without_chamber_mm"] = milli(static_cast<double>(longest_way_without_chamber()));
    // How far one has to go to stand in a chamber
    std::vector<std::size_t> chambers;
    std::set<std::int64_t> with_chamber;
    for (std::size_t i = 0; i < floors_.size(); ++i) {
        if (!floors_[i].chamber) continue;
        chambers.push_back(i);
        with_chamber.insert(floors_[i].x / kAcross +
                            part_.across * (floors_[i].z / kAcross + part_.across * (floors_[i].y / kUp)));
    }
    std::vector<float> way_to(floors_.size(), kNever);
    const auto reached = walk_from(chambers, true, way_to);
    double ways = 0.0;
    for (const std::size_t r : reached)
        ways += static_cast<double>(way_to[r]);
    auto& to_chamber = j["way_to_a_chamber_mm"];
    to_chamber["mean"] = reached.empty() ? std::int64_t{-1} : milli(ways / static_cast<double>(reached.size()));
    to_chamber["farthest"] = reached.empty() ? std::int64_t{-1} : milli(static_cast<double>(way_to[reached.back()]));
    j["blocks_with_chamber"] = static_cast<std::int64_t>(with_chamber.size());
    return j;
}

JsonValue Part::light(runtime::InfiniteWorldStreamer& streamer) const {
    constexpr std::array<const char*, 11> kNames{
        "of the place", "hanging lantern", "lamp of a person", "stalker",  "tubeworms", "fungus",
        "hoist",        "flare",           "sparks",           "waystone", "guide mark"};
    std::map<ChunkCoord3D, std::vector<runtime::LightSource>> lights;
    std::map<std::string, std::pair<std::int64_t, std::int64_t>> by_kind; // Blocks, and those without a light
    JsonValue j = JsonValue::object();
    std::map<std::string, std::int64_t> sources;
    for (std::int64_t i = 0; i < part_.across * part_.across * part_.up; ++i) {
        const ChunkCoord3D c{low_.x + i % part_.across, low_.y + i / (part_.across * part_.across),
                             low_.z + i / part_.across % part_.across};
        const auto& here = lights[c] = streamer.planned_lights(c);
        for (const auto& l : here)
            ++sources[kNames[static_cast<std::size_t>(l.shine.of)]];
        auto& [all, without] = by_kind[runtime::chunk_archetype_name(streamer.ensure_plan(c.x, c.y, c.z)->archetype)];
        ++all;
        without += here.empty() ? 1 : 0;
    }
    for (const auto& [name, n] : sources)
        j["sources"][name] = n;
    for (const auto& [kind, n] : by_kind) {
        j["blocks"][kind]["all"] = n.first;
        j["blocks"][kind]["without_a_light"] = n.second;
    }
    std::int64_t dark = 0;
    for (const auto& f : floors_) {
        const Vec3Mm eye{low_.x * kChunkExtentMm + f.x * 1'024 + 512,
                         low_.y * kChunkExtentMm + std::llround((static_cast<double>(f.height_m) + 1.5) * 1000.0),
                         low_.z * kChunkExtentMm + f.z * 1'024 + 512};
        const ChunkCoord3D c{floor_div(eye.x, kChunkExtentMm), floor_div(eye.y, kChunkExtentMm),
                             floor_div(eye.z, kChunkExtentMm)};
        bool reached = false;
        for (int k = 0; k < 27 && !reached; ++k) {
            // Around the part that is counted there are lights as well.
            const ChunkCoord3D beside{c.x + k % 3 - 1, c.y + k / 3 % 3 - 1, c.z + k / 9 - 1};
            const auto [it, beyond] = lights.try_emplace(beside);
            if (beyond) it->second = streamer.planned_lights(beside);
            reached = std::ranges::any_of(it->second, [&](const runtime::LightSource& l) {
                return std::hypot(static_cast<double>(l.at_mm.x - eye.x), static_cast<double>(l.at_mm.y - eye.y),
                                  static_cast<double>(l.at_mm.z - eye.z)) <
                       static_cast<double>(l.shine.reach_m) * 1000.0;
            });
        }
        dark += reached ? 0 : 1;
    }
    j["floors_out_of_reach_milli"] =
        floors_.empty() ? std::int64_t{0} : dark * 1000 / static_cast<std::int64_t>(floors_.size());
    return j;
}

// Each built place with its size, over as many blocks as it takes
JsonValue built_places(runtime::InfiniteWorldStreamer& streamer, const CensusPart& part, ChunkCoord3D low) {
    enum class Built : std::uint8_t { Settlement, Dungeon, Mine };
    std::map<std::pair<Built, ChunkCoord3D>, AabbMm> blocks;
    for (std::int64_t i = 0; i < part.across * part.across * part.up; ++i) {
        const ChunkCoord3D c{low.x + i % part.across, low.y + i / (part.across * part.across),
                             low.z + i / part.across % part.across};
        const auto plan = streamer.ensure_plan(c.x, c.y, c.z);
        std::optional<Built> what;
        if (plan->has_settlement) {
            what = Built::Settlement;
        } else if (plan->has_dungeon_plan) {
            what = Built::Dungeon;
        } else if (plan->has_mine_plan) {
            what = Built::Mine;
        }
        if (!what) continue;
        const Built built = *what;
        constexpr std::int64_t kFar = std::numeric_limits<std::int64_t>::max() / 4;
        AabbMm box{{kFar, kFar, kFar}, {-kFar, -kFar, -kFar}};
        const auto hold = [&box](Vec3Mm a, Vec3Mm b) {
            box.min = {std::min(box.min.x, a.x), std::min(box.min.y, a.y), std::min(box.min.z, a.z)};
            box.max = {std::max(box.max.x, b.x), std::max(box.max.y, b.y), std::max(box.max.z, b.z)};
        };
        const Vec3Mm corner{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
        for (const auto& s : plan->prop_colliders) {
            const Vec3Mm m{corner.x + s.local_mm.x, corner.y + s.local_mm.y, corner.z + s.local_mm.z};
            const Vec3Mm h = s.half_extents_mm;
            hold({m.x - h.x, m.y - h.y, m.z - h.z}, {m.x + h.x, m.y + h.y, m.z + h.z});
        }
        if (box.min.x <= box.max.x) blocks[{built, c}] = box;
    }
    JsonValue places = JsonValue::array();
    while (!blocks.empty()) {
        const Built what = blocks.begin()->first.first;
        std::vector<ChunkCoord3D> next{blocks.begin()->first.second};
        AabbMm box = blocks.begin()->second;
        blocks.erase(blocks.begin());
        std::int64_t n = 0;
        while (!next.empty()) {
            const ChunkCoord3D c = next.back();
            next.pop_back();
            ++n;
            for (const auto& d :
                 std::array<ChunkCoord3D, 6>{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}}) {
                const ChunkCoord3D o{c.x + d.x, c.y + d.y, c.z + d.z};
                const auto it = blocks.find({what, o});
                if (it == blocks.end()) continue;
                box.min = {std::min(box.min.x, it->second.min.x), std::min(box.min.y, it->second.min.y),
                           std::min(box.min.z, it->second.min.z)};
                box.max = {std::max(box.max.x, it->second.max.x), std::max(box.max.y, it->second.max.y),
                           std::max(box.max.z, it->second.max.z)};
                blocks.erase(it);
                next.push_back(o);
            }
        }
        JsonValue place = JsonValue::object();
        constexpr std::array<const char*, 3> kNames{"settlement", "dungeon", "mine"};
        place["kind"] = kNames[static_cast<std::size_t>(what)];
        place["blocks"] = n;
        place["east_mm"] = box.max.x - box.min.x;
        place["up_mm"] = box.max.y - box.min.y;
        place["south_mm"] = box.max.z - box.min.z;
        places.mutable_array().push_back(std::move(place));
    }
    return places;
}

std::string name_of(ChunkCoord3D c) {
    return std::to_string(c.x) + " " + std::to_string(c.y) + " " + std::to_string(c.z);
}

JsonValue nearest_cavern(runtime::InfiniteWorldStreamer& streamer, ChunkCoord3D from) {
    constexpr std::int64_t kChunks = generation::speleogenesis::kChunksPerRegionAxis;
    const generation::speleogenesis::RegionCoord home{floor_div(from.x, kChunks), floor_div(from.y, kChunks),
                                                      floor_div(from.z, kChunks)};
    const Vec3Mm start{from.x * kChunkExtentMm + kChunkExtentMm / 2, from.y * kChunkExtentMm + kChunkExtentMm / 2,
                       from.z * kChunkExtentMm + kChunkExtentMm / 2};
    JsonValue nearest = JsonValue::object();
    double least_m = std::numeric_limits<double>::max();
    std::int64_t caverns = 0;
    for (int i = 0; i < 27; ++i) {
        const generation::speleogenesis::RegionCoord r{home.x + i % 3 - 1, home.y + i / 3 % 3 - 1, home.z + i / 9 - 1};
        const auto plan = streamer.ensure_plan(r.x * kChunks, r.y * kChunks, r.z * kChunks);
        const auto net = streamer.ensure_region_network(r, plan->region_profile_id);
        if (!net) continue;
        for (const auto& m : net->mega_caverns) {
            Vec3Mm at{};
            if (!world_position_to_mm(m.center, &at)) continue;
            ++caverns;
            const auto beyond = [](std::int64_t d, std::int64_t span) {
                return std::max<std::int64_t>(std::llabs(d) - span / 2, 0);
            };
            const auto x = static_cast<double>(beyond(at.x - start.x, m.span_x_mm));
            const auto y = static_cast<double>(beyond(at.y - start.y, m.vault_height_mm));
            const auto z = static_cast<double>(beyond(at.z - start.z, m.span_z_mm));
            const double away = std::sqrt(x * x + y * y + z * z) * 0.001;
            if (away >= least_m) continue;
            least_m = away;
            nearest["away_mm"] = static_cast<std::int64_t>(std::llround(away * 1000.0));
            nearest["up_mm"] = at.y - start.y;
            nearest["span_mm"] = std::max(m.span_x_mm, m.span_z_mm);
            nearest["height_mm"] = m.vault_height_mm;
            nearest["chunk"] = name_of(
                {floor_div(at.x, kChunkExtentMm), floor_div(at.y, kChunkExtentMm), floor_div(at.z, kChunkExtentMm)});
        }
    }
    nearest["in_27_regions"] = caverns;
    return nearest;
}

} // namespace

JsonValue take_census(const Seed128& seed, const CensusPart& part) {
    const auto blocks = static_cast<std::size_t>(part.across * part.across * part.up);
    auto streamer = std::make_unique<runtime::InfiniteWorldStreamer>(seed, 1u, 32u, blocks * 3u + 400u);
    const ChunkCoord3D low{part.middle.x - part.across / 2, part.middle.y - part.up / 2,
                           part.middle.z - part.across / 2};
    const Part rock(*streamer, part);
    JsonValue j = rock.report();
    j["light"] = rock.light(*streamer);
    j["seed"] = hex_encode(seed);
    j["version"] = std::string(kEngineVersion);

    std::map<std::string, std::int64_t> kinds, people;
    std::map<std::string, std::pair<std::int64_t, ChunkCoord3D>> nearest; // A level up or down counts as four blocks
    std::set<std::string> sentences;
    JsonValue settlements = JsonValue::array();
    std::int64_t persons = 0;
    for (std::int64_t i = 0; i < part.across * part.across * part.up; ++i) {
        const ChunkCoord3D c{low.x + i % part.across, low.y + i / (part.across * part.across),
                             low.z + i / part.across % part.across};
        const auto plan = streamer->ensure_plan(c.x, c.y, c.z);
        const std::string kind = runtime::chunk_archetype_name(plan->archetype);
        ++kinds[kind];
        const std::int64_t away =
            std::llabs(c.x - part.middle.x) + std::llabs(c.y - part.middle.y) * 4 + std::llabs(c.z - part.middle.z);
        const auto [first, is_new] = nearest.try_emplace(kind, away, c);
        if (!is_new && away < first->second.first) first->second = {away, c};
        JsonValue names = JsonValue::array();
        for (const auto& e : streamer->planned_inhabitants(c)) {
            if (e.kind != runtime::InteractiveKind::NpcExplorer) continue;
            ++persons;
            ++people[e.name];
            sentences.insert(e.speech_or_lore);
            names.mutable_array().emplace_back(e.name + ": " + e.speech_or_lore);
        }
        if (!plan->has_settlement) continue;
        JsonValue s = JsonValue::object();
        s["chunk"] = name_of(c);
        s["persons"] = std::move(names);
        settlements.mutable_array().push_back(std::move(s));
    }
    for (const auto& [kind, n] : kinds)
        j["kinds"][kind] = n;
    for (const auto& [kind, where] : nearest)
        j["nearest_of_kind"][kind] = name_of(where.second);
    j["persons"] = persons;
    JsonValue names = JsonValue::array();
    for (const auto& [name, n] : people)
        names.mutable_array().emplace_back(name);
    j["names"] = std::move(names);
    JsonValue said = JsonValue::array();
    for (const auto& s : sentences)
        said.mutable_array().emplace_back(s);
    j["sentences"] = std::move(said);
    j["settlements"] = std::move(settlements);
    j["built_places"] = built_places(*streamer, part, low);
    if (part.caverns) j["nearest_great_cavern"] = nearest_cavern(*streamer, part.middle);
    return j;
}

} // namespace islwe::tools
