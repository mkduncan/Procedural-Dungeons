#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/navigation/walk_mesh.hpp"

#include <Recast.h>
#include <RecastAlloc.h>

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdlib>
#include <map>
#include <tuple>
#include <utility>

// Tiles of ALG-NAV-WALK-RECAST-v3 (§12.3.1). The height field is filled in whole numbers: a point in the middle of each
// cell is rock or not. Slope, steps, ledges and walls are decided here, on that field. Recast makes regions, contours
// and polygons of what is left. It calculates in units of one cell (256 mm), so its fractions are exact.
namespace islwe::navigation {
namespace {

constexpr const RecastReferenceProfileV3& kP = kWalkProfile;
constexpr std::int64_t kCs = kP.cs_mm;
constexpr std::int64_t kCh = kP.ch_mm;
constexpr int kInner = WalkTile::kCells;
constexpr int kBorder = kP.border_size_cells;
constexpr int kWidth = kInner + 2 * kBorder;
constexpr int kColumns = kWidth * kWidth;
constexpr int kBelow = 8;  // Cells under the chunk: a floor at its lower edge needs what it stands on
constexpr int kAbove = 24; // Cells over it: a floor at its upper edge needs its room
constexpr int kLevels = kBelow + 256 + kAbove;
constexpr int kWords = (kLevels + 63) / 64;
constexpr std::int64_t kHeightErrorMm = 2;           // Of the height of a floor
constexpr std::uint8_t kGateBit = 32u;               // Of an area number of Recast
constexpr std::array<int, 4> kStepX = {-1, 0, 1, 0}; // As in Recast
constexpr std::array<int, 4> kStepZ = {0, 1, 0, -1};

static_assert(kInner * kCs == kP.tile_extent_mm && 256 * kCh == kP.tile_extent_mm);

constexpr int column_of(int x, int z) noexcept {
    return z * kWidth + x;
}
constexpr std::int64_t center_xz(int cell) noexcept {
    return (cell - kBorder) * kCs + kCs / 2;
}
constexpr std::int64_t center_y(int level) noexcept {
    return (level - kBelow) * kCh + kCh / 2;
}

class Bits {
public:
    Bits() : words_(static_cast<std::size_t>(kColumns) * kWords, 0ull) {}
    [[nodiscard]] bool at(int column, int level) const noexcept {
        return ((words_[index(column, level)] >> (level & 63)) & 1ull) != 0ull;
    }
    void set(int column, int level) noexcept { words_[index(column, level)] |= 1ull << (level & 63); }

private:
    static std::size_t index(int column, int level) noexcept {
        return static_cast<std::size_t>(column) * kWords + static_cast<std::size_t>(level >> 6);
    }
    std::vector<std::uint64_t> words_;
};

struct Top {
    int column{0};
    std::int64_t y_mm{0}; // From the lower edge of the chunk
    bool flat{false};
};

struct Floor {
    int y{0};     // First open level
    int clear{0}; // Open levels from there
    std::int64_t height_mm{0};
    bool flat{false};
    bool steep{false};
    bool wall{false};
    bool ledge{false};
    bool gate{false};
    WalkArea area{WalkArea::None};
    std::array<int, 4> beside{-1, -1, -1, -1}; // Floor that one step in this direction leads to
};

class GroundField {
public:
    GroundField(ChunkCoord3D chunk, const WalkGround& ground, const WalkBuild& how)
        : ground_(ground),
          origin_{chunk.x * kP.tile_extent_mm, chunk.y * kP.tile_extent_mm, chunk.z * kP.tile_extent_mm},
          fresh_(static_cast<std::size_t>(kColumns), true) {
        if (how.before != nullptr && how.changed_mm != nullptr) take_unchanged(*how.before, *how.changed_mm);
        constexpr std::int64_t kCube = 4'096;
        for (std::int64_t z = -kCube; z <= kP.tile_extent_mm; z += kCube)
            for (std::int64_t x = -kCube; x <= kP.tile_extent_mm; x += kCube)
                for (std::int64_t y = -kCube; y <= kP.tile_extent_mm; y += kCube)
                    if (!stopped()) fill(Vec3Mm{x, y, z}, kCube);
        if (stopped()) return;
        find_rock(how.before);
        if (how.rock_out != nullptr) *how.rock_out = found_;
        all_ = rock_;
        for (const WalkSolid& s : ground.solids)
            if (!s.gate) add_solid(s);
        std::sort(tops_.begin(), tops_.end(), [](const Top& a, const Top& b) {
            return std::tie(a.column, a.y_mm, a.flat) < std::tie(b.column, b.y_mm, b.flat);
        });
        find_floors();
        find_slopes();
        find_neighbours();
        set_areas();
    }

    [[nodiscard]] const std::vector<Floor>& floors() const noexcept { return floors_; }
    [[nodiscard]] int first(int column) const noexcept { return first_[static_cast<std::size_t>(column)]; }
    [[nodiscard]] bool solid(int column, int level) const noexcept { return all_.at(column, level); }
    [[nodiscard]] bool stopped() const { return ground_.stop && ground_.stop(); }

private:
    void take_unchanged(const WalkRock& before, const std::vector<AabbMm>& changed_mm) {
        for (int column = 0; column < kColumns; ++column) {
            const Vec3Mm at = world(center_xz(column % kWidth), 0, center_xz(column / kWidth));
            const auto c = static_cast<std::size_t>(column);
            fresh_[c] = std::any_of(changed_mm.begin(), changed_mm.end(), [&](const AabbMm& b) {
                return at.x >= b.min.x && at.x <= b.max.x && at.z >= b.min.z && at.z <= b.max.z;
            });
            if (fresh_[c]) continue;
            for (std::uint32_t i = before.first[c]; i < before.first[c + 1u]; ++i)
                for (int y = before.runs[i].from; y < before.runs[i].to; ++y)
                    rock_.set(column, y);
        }
    }

    // The runs of rock in every column, and their surfaces to within 2 mm
    void find_rock(const WalkRock* before) {
        found_.first.reserve(static_cast<std::size_t>(kColumns) + 1u);
        for (int column = 0; column < kColumns; ++column) {
            const auto c = static_cast<std::size_t>(column);
            found_.first.push_back(static_cast<std::uint32_t>(found_.runs.size()));
            if (!fresh_[c]) {
                found_.runs.insert(found_.runs.end(), before->runs.begin() + before->first[c],
                                   before->runs.begin() + before->first[c + 1u]);
                continue;
            }
            for (int y = 0; y < kLevels; ++y) {
                if (!rock_.at(column, y)) continue;
                WalkRock::Run run;
                run.from = static_cast<std::int16_t>(y);
                while (y < kLevels && rock_.at(column, y))
                    ++y;
                run.to = static_cast<std::int16_t>(y);
                if (y < kLevels) {
                    const std::int64_t below = center_y(y - 1);
                    std::int64_t rock = below, open = center_y(y);
                    while (open - rock > kHeightErrorMm) {
                        const std::int64_t mid = rock + (open - rock) / 2;
                        const Vec3Mm at = world(center_xz(column % kWidth), mid, center_xz(column / kWidth));
                        (ground_.rock_mm(at) > 0 ? open : rock) = mid;
                    }
                    run.top_mm = static_cast<std::int16_t>(open - below);
                }
                found_.runs.push_back(run);
            }
        }
        found_.first.push_back(static_cast<std::uint32_t>(found_.runs.size()));
    }

    [[nodiscard]] Vec3Mm world(std::int64_t x, std::int64_t y, std::int64_t z) const noexcept {
        return Vec3Mm{origin_.x + x, origin_.y + y, origin_.z + z};
    }

    void fill(Vec3Mm low, std::int64_t size) {
        const int x0 = std::max(0, static_cast<int>(low.x / kCs) + kBorder);
        const int z0 = std::max(0, static_cast<int>(low.z / kCs) + kBorder);
        const int y0 = std::max(0, static_cast<int>(low.y / kCh) + kBelow);
        const int x1 = std::min(kWidth, static_cast<int>((low.x + size) / kCs) + kBorder);
        const int z1 = std::min(kWidth, static_cast<int>((low.z + size) / kCs) + kBorder);
        const int y1 = std::min(kLevels, static_cast<int>((low.y + size) / kCh) + kBelow);
        if (x0 >= x1 || y0 >= y1 || z0 >= z1) return;
        bool any_fresh = false;
        for (int z = z0; z < z1 && !any_fresh; ++z)
            for (int x = x0; x < x1 && !any_fresh; ++x)
                any_fresh = fresh_[static_cast<std::size_t>(column_of(x, z))];
        if (!any_fresh) return;

        const WalkGround::Block block =
            ground_.block
                ? ground_.block(AabbMm{world(low.x, low.y, low.z), world(low.x + size, low.y + size, low.z + size)})
                : WalkGround::Block::Mixed;
        if (block == WalkGround::Block::Open) return;
        if (block == WalkGround::Block::Solid) {
            for (int z = z0; z < z1; ++z)
                for (int x = x0; x < x1; ++x)
                    for (int y = y0; y < y1 && fresh_[static_cast<std::size_t>(column_of(x, z))]; ++y)
                        rock_.set(column_of(x, z), y);
            return;
        }
        if (size > 1'024) {
            const std::int64_t half = size / 2;
            for (int i = 0; i < 8; ++i)
                fill(Vec3Mm{low.x + (i & 1) * half, low.y + ((i >> 1) & 1) * half, low.z + (i >> 2) * half}, half);
            return;
        }
        for (int z = z0; z < z1; ++z) {
            for (int x = x0; x < x1; ++x) {
                if (!fresh_[static_cast<std::size_t>(column_of(x, z))]) continue;
                for (int y = y1 - 1; y >= y0;) {
                    const std::int64_t d = ground_.rock_mm(world(center_xz(x), center_y(y), center_xz(z)));
                    if (d <= 0) {
                        rock_.set(column_of(x, z), y);
                        --y;
                    } else {
                        // Nothing within half of the distance is rock.
                        y -= (block == WalkGround::Block::Edited)
                                 ? 1
                                 : 1 + static_cast<int>(std::min<std::int64_t>(d / 2 / kCh, kLevels));
                    }
                }
            }
        }
    }

    void add_solid(const WalkSolid& s) {
        const Vec3Mm c{s.center_mm.x - origin_.x, s.center_mm.y - origin_.y, s.center_mm.z - origin_.z};
        const std::int64_t rx = s.half_mm.x;
        const std::int64_t rz = s.shape == WalkSolid::Shape::Box ? s.half_mm.z : s.half_mm.x;
        for (int z = 0; z < kWidth; ++z) {
            const std::int64_t dz = center_xz(z) - c.z;
            if (std::llabs(dz) > rz) continue;
            for (int x = 0; x < kWidth; ++x) {
                const std::int64_t dx = center_xz(x) - c.x;
                if (std::llabs(dx) > rx) continue;
                std::int64_t half_y = s.half_mm.y;
                if (s.shape != WalkSolid::Shape::Box) {
                    const std::int64_t rest = rx * rx - dx * dx - dz * dz;
                    if (rest < 0) continue;
                    if (s.shape == WalkSolid::Shape::Sphere)
                        half_y = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(rest)));
                }
                bool any = false;
                for (int y = 0; y < kLevels; ++y) {
                    if (std::llabs(center_y(y) - c.y) > half_y) continue;
                    all_.set(column_of(x, z), y);
                    any = true;
                }
                if (any) tops_.push_back(Top{column_of(x, z), c.y + half_y, s.shape != WalkSolid::Shape::Sphere});
            }
        }
    }

    void find_floors() {
        first_.resize(static_cast<std::size_t>(kColumns) + 1u, 0);
        auto top = tops_.cbegin();
        for (int column = 0; column < kColumns; ++column) {
            first_[static_cast<std::size_t>(column)] = static_cast<int>(floors_.size());
            const auto tops_begin = top;
            while (top != tops_.cend() && top->column == column)
                ++top;
            for (int y = 1; y < kLevels; ++y) {
                if (!all_.at(column, y - 1) || all_.at(column, y)) continue;
                Floor f;
                f.y = y;
                int ceiling = y + 1;
                while (ceiling < kLevels && !all_.at(column, ceiling))
                    ++ceiling;
                f.clear = ceiling < kLevels ? ceiling - y : kLevels;
                set_height(column, tops_begin, top, f);
                floors_.push_back(f);
                y = ceiling;
            }
        }
        first_[static_cast<std::size_t>(kColumns)] = static_cast<int>(floors_.size());
    }

    void set_height(int column, std::vector<Top>::const_iterator tops_begin, std::vector<Top>::const_iterator tops_end,
                    Floor& f) const {
        const std::int64_t below = center_y(f.y - 1);
        const std::int64_t above = center_y(f.y);
        f.height_mm = below;
        for (std::uint32_t i = found_.first[static_cast<std::size_t>(column)];
             i < found_.first[static_cast<std::size_t>(column) + 1u]; ++i) {
            if (found_.runs[i].to == f.y) f.height_mm = below + found_.runs[i].top_mm;
        }
        for (auto it = tops_begin; it != tops_end; ++it) {
            if (it->y_mm < below || it->y_mm >= above || it->y_mm < f.height_mm) continue;
            f.height_mm = it->y_mm;
            f.flat = it->flat;
        }
    }

    // At most 38 degrees, from the smaller difference to the two neighbours of each axis
    void find_slopes() {
        for (int z = 0; z < kWidth; ++z) {
            for (int x = 0; x < kWidth; ++x) {
                const int column = column_of(x, z);
                for (int i = first(column); i < first(column + 1); ++i) {
                    Floor& f = floors_[static_cast<std::size_t>(i)];
                    if (f.flat) continue;
                    std::array<std::int64_t, 2> rise = {-1, -1};
                    for (int d = 0; d < 4; ++d) {
                        const int nx = x + kStepX[static_cast<std::size_t>(d)];
                        const int nz = z + kStepZ[static_cast<std::size_t>(d)];
                        if (nx < 0 || nz < 0 || nx >= kWidth || nz >= kWidth) continue;
                        const Floor* near = nullptr;
                        for (int k = first(column_of(nx, nz)); k < first(column_of(nx, nz) + 1); ++k) {
                            const Floor& n = floors_[static_cast<std::size_t>(k)];
                            if (std::abs(n.y - f.y) > kP.max_climb_cells) continue;
                            if (near == nullptr || std::abs(n.y - f.y) < std::abs(near->y - f.y)) near = &n;
                        }
                        if (near == nullptr) continue;
                        std::int64_t& r = rise[static_cast<std::size_t>(d & 1)];
                        const std::int64_t diff = std::llabs(near->height_mm - f.height_mm);
                        r = r < 0 ? diff : std::min(r, diff);
                    }
                    const std::int64_t gx = std::max<std::int64_t>(rise[0], 0), gz = std::max<std::int64_t>(rise[1], 0);
                    const std::int64_t most = kCs * kP.slope_rise_per_mille + kHeightErrorMm * 1'000;
                    f.steep = (gx * gx + gz * gz) * 1'000'000 > most * most;
                }
                // A thin thing lying low over ground that can be walked on can be stepped on.
                for (int i = first(column) + 1; i < first(column + 1); ++i) {
                    const Floor& under = floors_[static_cast<std::size_t>(i - 1)];
                    Floor& f = floors_[static_cast<std::size_t>(i)];
                    if (!under.steep && f.y - under.y <= kP.max_climb_cells) f.steep = false;
                }
            }
        }
    }

    void find_neighbours() {
        for (int z = 0; z < kWidth; ++z) {
            for (int x = 0; x < kWidth; ++x) {
                for (int i = first(column_of(x, z)); i < first(column_of(x, z) + 1); ++i) {
                    Floor& f = floors_[static_cast<std::size_t>(i)];
                    if (f.clear < kP.crawl_height_cells) continue;
                    for (std::size_t d = 0; d < 4; ++d) {
                        const int nx = x + kStepX[d], nz = z + kStepZ[d];
                        if (nx < 0 || nz < 0 || nx >= kWidth || nz >= kWidth) continue;
                        bool drop = false;
                        for (int k = first(column_of(nx, nz)); k < first(column_of(nx, nz) + 1); ++k) {
                            const Floor& n = floors_[static_cast<std::size_t>(k)];
                            const int top = std::min(f.y + f.clear, n.y + n.clear);
                            if (top - std::max(f.y, n.y) < kP.crawl_height_cells) continue;
                            const bool step = std::abs(n.y - f.y) <= kP.max_climb_cells &&
                                              std::llabs(n.height_mm - f.height_mm) <= kP.max_climb_mm;
                            if (step) f.beside[d] = k;
                            drop |= !step && n.height_mm < f.height_mm;
                        }
                        if (f.beside[d] >= 0) continue;
                        (drop ? f.ledge : f.wall) = true;
                    }
                }
            }
        }
    }

    [[nodiscard]] bool near_wall(const Floor& f) const noexcept {
        if (f.wall) return true;
        for (std::size_t d = 0; d < 4; ++d) {
            if (f.beside[d] < 0) continue;
            const Floor& n = floors_[static_cast<std::size_t>(f.beside[d])];
            if (n.wall) return true;
            for (const std::size_t e : {(d + 1u) & 3u, (d + 3u) & 3u})
                if (n.beside[e] >= 0 && floors_[static_cast<std::size_t>(n.beside[e])].wall) return true;
        }
        return false;
    }
    static_assert(kP.wall_radius_cells == 2 && kP.ledge_radius_cells == 1);

    void set_areas() {
        for (int column = 0; column < kColumns; ++column) {
            const Vec3Mm at = world(center_xz(column % kWidth), 0, center_xz(column / kWidth));
            for (int i = first(column); i < first(column + 1); ++i) {
                Floor& f = floors_[static_cast<std::size_t>(i)];
                if (f.y < kBelow || f.y >= kBelow + 256 || f.steep || f.clear < kP.crawl_height_cells) continue;
                if (f.ledge || near_wall(f)) continue;
                const Vec3Mm feet{at.x, origin_.y + f.height_mm, at.z};
                f.area = f.clear >= kP.stand_height_cells    ? WalkArea::Walk
                         : f.clear >= kP.crouch_height_cells ? WalkArea::Crouch
                                                             : WalkArea::Crawl;
                const std::int64_t depth = ground_.water_y_mm ? ground_.water_y_mm(feet) - feet.y : 0;
                if (depth > 0) {
                    const bool wades = f.area == WalkArea::Walk && depth <= kP.shallow_water_mm;
                    f.area = wades ? WalkArea::ShallowWater : WalkArea::None;
                }
                f.gate = std::any_of(ground_.solids.begin(), ground_.solids.end(), [&](const WalkSolid& s) {
                    return s.gate && std::llabs(feet.x - s.center_mm.x) <= s.half_mm.x &&
                           std::llabs(feet.z - s.center_mm.z) <= s.half_mm.z && feet.y <= s.center_mm.y + s.half_mm.y &&
                           feet.y >= s.center_mm.y - s.half_mm.y - 1'024;
                });
            }
        }
    }

    const WalkGround& ground_;
    Vec3Mm origin_{};
    std::vector<bool> fresh_; // By column: not taken from an earlier build
    WalkRock found_;
    Bits rock_;
    Bits all_;
    std::vector<Top> tops_;
    std::vector<Floor> floors_;
    std::vector<int> first_;
};

template <auto Free> struct Freed {
    template <class T> void operator()(T* p) const noexcept { Free(p); }
};

constexpr std::uint8_t area_number(const Floor& f) noexcept {
    return f.area == WalkArea::None
               ? std::uint8_t{RC_NULL_AREA}
               : static_cast<std::uint8_t>(static_cast<std::uint8_t>(f.area) | (f.gate ? kGateBit : std::uint8_t{0}));
}

// Regions that lie over each other get different layers, from the lowest up.
std::vector<std::uint8_t> number_layers(const rcCompactHeightfield& chf, WalkTile& tile) {
    using Cells = std::bitset<static_cast<std::size_t>(kInner) * kInner>;
    struct Region {
        int lowest{INT32_MAX};
        std::unique_ptr<Cells> cells;
    };
    std::vector<Region> regions(static_cast<std::size_t>(chf.maxRegions) + 1u);
    for (int z = 0; z < kInner; ++z) {
        for (int x = 0; x < kInner; ++x) {
            const rcCompactCell& c = chf.cells[column_of(x + kBorder, z + kBorder)];
            for (unsigned i = c.index; i < c.index + static_cast<unsigned>(c.count); ++i) {
                const std::uint16_t id = chf.spans[i].reg;
                if (id == 0u || (id & RC_BORDER_REG) != 0u) continue;
                Region& r = regions[id];
                if (!r.cells) r.cells = std::make_unique<Cells>();
                r.cells->set(static_cast<std::size_t>(z) * kInner + static_cast<std::size_t>(x));
                r.lowest = std::min<int>(r.lowest, chf.spans[i].y);
            }
        }
    }
    std::vector<std::size_t> order;
    for (std::size_t id = 1; id < regions.size(); ++id)
        if (regions[id].cells) order.push_back(id);
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return std::pair{regions[a].lowest, a} < std::pair{regions[b].lowest, b};
    });
    std::vector<std::uint8_t> layer_of(regions.size(), 0u);
    std::vector<Cells> layers;
    for (const std::size_t id : order) {
        const Cells& cells = *regions[id].cells;
        std::size_t layer = 0;
        while (layer < layers.size() && (layers[layer] & cells).any())
            ++layer;
        if (layer >= static_cast<std::size_t>(kP.max_layers_per_tile)) {
            layer_of[id] = UINT8_MAX;
            ++tile.regions_beyond_layers;
            continue;
        }
        if (layer == layers.size()) layers.emplace_back();
        layers[layer] |= cells;
        layer_of[id] = static_cast<std::uint8_t>(layer);
    }
    tile.layers = static_cast<std::uint8_t>(layers.size());
    return layer_of;
}

// A region of one or two cells can have a contour of fewer than three corners. It gets no polygon then, and ways that
// lead over it would be missing. So it becomes a part of a region beside it. Returns whether there was one.
// The same becomes of what lies in a hole whose contour encloses no more than one cell. Recast rounds its area to 0 and
// takes it for a second outline of the region around it. The other holes of that region are joined to it then, and the
// ground around the region's pillars is no longer connected to the rest.
bool give_away_tiny_regions(rcCompactHeightfield& chf, const rcContourSet& contours) {
    const auto inside = [](std::uint16_t region) { return region != 0u && (region & RC_BORDER_REG) == 0u; };
    std::vector<bool> has_contour(static_cast<std::size_t>(chf.maxRegions) + 1u, false);
    for (int i = 0; i < contours.nconts; ++i)
        has_contour[contours.conts[i].reg] = true;
    std::map<std::uint16_t, const rcContour*> outlines;
    for (int i = 0; i < contours.nconts; ++i) {
        const rcContour* hole = &contours.conts[i];
        if (hole->nverts == 0) continue; // It was joined to the outline.
        const auto [outline, is_first] = outlines.try_emplace(hole->reg, hole);
        if (is_first) continue;
        if (hole->nrverts > outline->second->nrverts) std::swap(hole, outline->second);
        for (int k = 0; k < hole->nrverts; ++k) {
            const auto within = static_cast<std::uint16_t>(hole->rverts[k * 4 + 3] & RC_CONTOUR_REG_MASK);
            if (inside(within)) has_contour[within] = false;
        }
    }
    struct Cell {
        int column{0};
        unsigned span{0};
    };
    std::map<std::uint16_t, std::vector<Cell>> tiny;
    for (int column = 0; column < kColumns; ++column) {
        const rcCompactCell& c = chf.cells[column];
        for (unsigned i = c.index; i < c.index + static_cast<unsigned>(c.count); ++i)
            if (inside(chf.spans[i].reg) && !has_contour[chf.spans[i].reg])
                tiny[chf.spans[i].reg].push_back({column, i});
    }
    struct Beside {
        int same_area{0}; // Cells at the common edge
        int cells{0};
        std::uint8_t area{RC_NULL_AREA};
    };
    bool any = false;
    for (const auto& [region, cells] : tiny) {
        std::map<std::uint16_t, Beside> beside;
        for (const Cell& cell : cells) {
            for (std::size_t d = 0; d < 4; ++d) {
                const int con = rcGetCon(chf.spans[cell.span], static_cast<int>(d));
                if (con == RC_NOT_CONNECTED) continue;
                const unsigned other =
                    chf.cells[cell.column + kStepX[d] + kStepZ[d] * kWidth].index + static_cast<unsigned>(con);
                const std::uint16_t r = chf.spans[other].reg;
                if (!inside(r) || !has_contour[r]) continue;
                if (((chf.areas[other] ^ chf.areas[cell.span]) & kGateBit) != 0u) continue;
                Beside& b = beside[r];
                b.same_area += chf.areas[other] == chf.areas[cell.span] ? 1 : 0;
                ++b.cells;
                b.area = chf.areas[other];
            }
        }
        std::uint16_t best = 0;
        for (const auto& [r, b] : beside) {
            const bool over = std::any_of(cells.begin(), cells.end(), [&](const Cell& cell) {
                const rcCompactCell& c = chf.cells[cell.column];
                return std::any_of(&chf.spans[c.index], &chf.spans[c.index] + c.count,
                                   [&](const rcCompactSpan& s) { return s.reg == r; });
            });
            if (over) continue;
            const Beside& most = beside[best == 0u ? r : best];
            if (best == 0u || std::pair{b.same_area, b.cells} > std::pair{most.same_area, most.cells}) best = r;
        }
        if (best == 0u) continue;
        for (const Cell& cell : cells) {
            chf.spans[cell.span].reg = best;
            chf.areas[cell.span] = beside[best].area;
        }
        any = true;
    }
    return any;
}

// Recast makes the outline of each region simpler on its own. Where only one of two regions meets a third thing at a
// point of their common edge, that point is a corner for this one alone. Then they have no edge in common, and no way
// leads from one to the other. So both get the corners of both. False: no memory
bool match_common_edges(rcContourSet& contours) {
    struct Corner {
        int x{0}, y{0}, z{0};
    };
    const auto region_of = [](const int* v) { return v[3] & RC_CONTOUR_REG_MASK; };
    // The corners of a region's edge with another one, by (region, other)
    std::map<std::pair<int, int>, std::vector<Corner>> corners;
    for (int c = 0; c < contours.nconts; ++c) {
        const rcContour& contour = contours.conts[c];
        for (int i = 0; i < contour.nverts; ++i) {
            const int* v = &contour.verts[i * 4];
            const int* next = &contour.verts[(i + 1) % contour.nverts * 4];
            if (region_of(v) == 0) continue;
            auto& of_edge = corners[{contour.reg, region_of(v)}];
            of_edge.push_back({v[0], v[1], v[2]});
            of_edge.push_back({next[0], next[1], next[2]});
        }
    }
    // The points between two corners of a region, along its outline before that was made simpler
    const auto between = [&](int region, const int* from, const int* to) {
        std::vector<Corner> points;
        for (int c = 0; c < contours.nconts; ++c) {
            const rcContour& raw = contours.conts[c];
            if (raw.reg != region) continue;
            for (int i = 0; i < raw.nrverts; ++i) {
                const int* v = &raw.rverts[i * 4];
                if (v[0] != from[0] || v[2] != from[2]) continue;
                points.clear();
                for (int step = 1; step <= raw.nrverts; ++step) {
                    v = &raw.rverts[(i + step) % raw.nrverts * 4];
                    if (region_of(v) != region_of(from)) break; // The region beyond the edge that ends here
                    if (v[0] == to[0] && v[2] == to[2]) return points;
                    points.push_back({v[0], v[1], v[2]});
                }
            }
        }
        points.clear();
        return points;
    };
    for (int c = 0; c < contours.nconts; ++c) {
        rcContour& contour = contours.conts[c];
        std::vector<int> verts;
        for (int i = 0; i < contour.nverts; ++i) {
            const int* v = &contour.verts[i * 4];
            verts.insert(verts.end(), v, v + 4);
            const auto others = corners.find({region_of(v), contour.reg});
            if (region_of(v) == 0 || others == corners.end()) continue;
            for (const Corner& at : between(contour.reg, v, &contour.verts[(i + 1) % contour.nverts * 4])) {
                const auto other = std::find_if(others->second.begin(), others->second.end(), [&](const Corner& o) {
                    return o.x == at.x && o.z == at.z && std::abs(o.y - at.y) <= kP.max_climb_cells;
                });
                if (other != others->second.end())
                    verts.insert(verts.end(), {other->x, other->y, other->z, v[3] & ~RC_BORDER_VERTEX});
            }
        }
        if (verts.size() == static_cast<std::size_t>(contour.nverts) * 4u) continue;
        auto* more = static_cast<int*>(rcAlloc(verts.size() * sizeof(int), RC_ALLOC_PERM));
        if (more == nullptr) return false;
        std::copy(verts.begin(), verts.end(), more);
        rcFree(contour.verts);
        contour.verts = more;
        contour.nverts = static_cast<int>(verts.size() / 4u);
    }
    return true;
}

// The floor of a column of the chunk that a polygon lies on. When Recast removes a corner, it joins polygons of several
// regions and no longer says which; their floor is the one at their height.
const rcCompactSpan* floor_of(const rcCompactHeightfield& chf, const WalkTile& tile, const WalkTile::Polygon& p,
                              std::uint16_t region, int x, int z) {
    const std::int64_t at = tile.height_mm(p, x * kCs + kCs / 2, z * kCs + kCs / 2);
    const rcCompactCell& c = chf.cells[column_of(x + kBorder, z + kBorder)];
    const rcCompactSpan* found = nullptr;
    std::int64_t nearest = (kP.max_climb_cells + 1) * kCh;
    for (unsigned i = c.index; i < c.index + static_cast<unsigned>(c.count); ++i) {
        const rcCompactSpan& s = chf.spans[i];
        if (s.reg == 0u || (s.reg & RC_BORDER_REG) != 0u) continue;
        if (region != RC_MULTIPLE_REGS && s.reg != region) continue;
        const std::int64_t d = std::llabs((s.y - kBelow) * kCh - at);
        if (region == RC_MULTIPLE_REGS && d >= nearest) continue;
        if (found != nullptr && d >= nearest) continue;
        nearest = d;
        found = &s;
    }
    return found;
}

void add_border_edge(const rcCompactHeightfield& chf, const rcPolyMesh& mesh, std::size_t polygon, std::size_t edge,
                     std::uint8_t side, WalkTile& tile) {
    const WalkTile::Polygon& p = tile.polygons[polygon];
    const WalkTile::Vertex& a = tile.vertices[p.vertex[edge]];
    const WalkTile::Vertex& b = tile.vertices[p.vertex[(edge + 1u) % p.vertices]];
    const bool along_z = (side & 1u) == 0u;
    const int from = std::min(along_z ? a.z : a.x, along_z ? b.z : b.x);
    const int to = std::max(along_z ? a.z : a.x, along_z ? b.z : b.x);
    WalkTile::BorderEdge out;
    out.side = side;
    out.edge = static_cast<std::uint8_t>(edge);
    out.polygon = static_cast<std::uint16_t>(polygon);
    out.from = static_cast<std::int16_t>(from);
    out.floors.assign(static_cast<std::size_t>(to - from), WalkTile::kNoFloor);
    for (int t = from; t < to; ++t) {
        const int x = along_z ? (side == 0u ? 0 : kInner - 1) : t;
        const int z = along_z ? t : (side == 3u ? 0 : kInner - 1);
        const rcCompactSpan* s = floor_of(chf, tile, p, mesh.regs[polygon], x, z);
        if (s != nullptr && rcGetCon(*s, side) != RC_NOT_CONNECTED)
            out.floors[static_cast<std::size_t>(t - from)] = static_cast<std::int16_t>(s->y - kBelow);
    }
    tile.border.push_back(std::move(out));
}

const rcCompactSpan* span_at(const rcCompactHeightfield& chf, int column, int y) {
    const rcCompactCell& c = chf.cells[column];
    for (unsigned i = c.index; i < c.index + static_cast<unsigned>(c.count); ++i)
        if (chf.spans[i].y == y) return &chf.spans[i];
    return nullptr;
}

constexpr bool in_chunk(int level) noexcept {
    return level >= kBelow && level < kBelow + 256;
}

// Calls `see` for every step from a floor of the chunk to one above or below the chunk.
template <typename See> void each_slope(const GroundField& field, See&& see) {
    for (int x = 0; x < kInner; ++x) {
        for (int z = 0; z < kInner; ++z) {
            const int column = column_of(x + kBorder, z + kBorder);
            for (std::uint8_t side = 0; side < 4; ++side) {
                for (int i = field.first(column); i < field.first(column + 1); ++i) {
                    const Floor& f = field.floors()[static_cast<std::size_t>(i)];
                    if (f.area == WalkArea::None || f.beside[side] < 0) continue;
                    const Floor& other = field.floors()[static_cast<std::size_t>(f.beside[side])];
                    if (!in_chunk(other.y)) see(x, z, side, f, other);
                }
            }
        }
    }
}

// Recast leaves out a region that is small and stands alone. Its ground can go on above or below the chunk, so each of
// its cells becomes a polygon. Returns the cells, and gives those of each region a number.
std::vector<const rcCompactSpan*> keep_small_slopes(const GroundField& field, rcCompactHeightfield& chf,
                                                    std::vector<int>& columns) {
    std::vector<const rcCompactSpan*> cells;
    each_slope(field, [&](int x, int z, std::uint8_t, const Floor& f, const Floor&) {
        const rcCompactSpan* const first = span_at(chf, column_of(x + kBorder, z + kBorder), f.y);
        if (first == nullptr || first->reg != 0u) return;
        const auto region = ++chf.maxRegions;
        const auto take = [&](int column, const rcCompactSpan* s) {
            chf.spans[s - chf.spans].reg = region;
            cells.push_back(s);
            columns.push_back(column);
        };
        std::size_t next = cells.size();
        take(column_of(x + kBorder, z + kBorder), first);
        for (; next < cells.size(); ++next) {
            for (std::size_t d = 0; d < 4; ++d) {
                const int con = rcGetCon(*cells[next], static_cast<int>(d));
                if (con == RC_NOT_CONNECTED) continue;
                const int column = columns[next] + kStepX[d] + kStepZ[d] * kWidth;
                const unsigned i = chf.cells[column].index + static_cast<unsigned>(con);
                if (chf.spans[i].reg == 0u && chf.areas[i] != RC_NULL_AREA) take(column, &chf.spans[i]);
            }
        }
    });
    return cells;
}

void add_small_slopes(const rcCompactHeightfield& chf, const std::vector<const rcCompactSpan*>& cells,
                      const std::vector<int>& columns, const std::vector<std::uint8_t>& layer_of, WalkTile& tile) {
    const std::size_t first = tile.polygons.size();
    for (std::size_t n = 0; n < cells.size(); ++n) {
        const rcCompactSpan& s = *cells[n];
        const int x = columns[n] % kWidth - kBorder, z = columns[n] / kWidth - kBorder;
        const auto y_mm = static_cast<std::int32_t>((s.y - kBelow) * kCh);
        WalkTile::Polygon p;
        p.vertices = 4;
        p.layer = layer_of[s.reg];
        const std::uint8_t area = chf.areas[&s - chf.spans];
        p.area = p.layer == UINT8_MAX ? WalkArea::None : static_cast<WalkArea>(area & (kGateBit - 1u));
        p.gate = (area & kGateBit) != 0u;
        p.first_height = static_cast<std::uint32_t>(tile.heights.size());
        p.height_count = 2;
        std::array<WalkTile::Point, 4> corners{};
        for (std::size_t j = 0; j < 4; ++j) { // The edge after corner j is that on side j.
            const int cx = x + (j == 2u || j == 3u ? 1 : 0), cz = z + (j == 1u || j == 2u ? 1 : 0);
            corners[j] = {static_cast<std::int32_t>(cx * kCs), y_mm, static_cast<std::int32_t>(cz * kCs)};
            p.vertex[j] = static_cast<std::uint16_t>(tile.vertices.size());
            tile.vertices.push_back({static_cast<std::uint16_t>(cx), static_cast<std::uint16_t>(cz), y_mm});
            p.neighbour[j] = WalkTile::kNoNeighbour;
            const int con = rcGetCon(s, static_cast<int>(j));
            if (con == RC_NOT_CONNECTED) continue;
            const rcCompactSpan* const other =
                &chf.spans[chf.cells[columns[n] + kStepX[j] + kStepZ[j] * kWidth].index + static_cast<unsigned>(con)];
            const auto at = std::find(cells.begin(), cells.end(), other);
            if (at != cells.end())
                p.neighbour[j] = static_cast<std::uint16_t>(first + static_cast<std::size_t>(at - cells.begin()));
        }
        tile.heights.push_back({corners[0], corners[1], corners[2]});
        tile.heights.push_back({corners[0], corners[2], corners[3]});
        tile.polygons.push_back(p);
    }
}

void add_slopes(const GroundField& field, const rcCompactHeightfield& chf, const std::vector<std::uint16_t>& regions,
                WalkTile& tile) {
    each_slope(field, [&](int x, int z, std::uint8_t side, const Floor& f, const Floor& other) {
        const rcCompactSpan* const s = span_at(chf, column_of(x + kBorder, z + kBorder), f.y);
        if (s == nullptr || s->reg == 0u || (s->reg & RC_BORDER_REG) != 0u) return;
        const Vec3Mm at{x * kCs + kCs / 2, (f.y - kBelow) * kCh, z * kCs + kCs / 2};
        // The outline of a region is simpler than its cells, so a cell at its edge can lie beside it.
        std::int64_t nearest = (2 * kCs) * (2 * kCs) + 1;
        std::size_t polygon = tile.polygons.size();
        for (std::size_t i = 0; i < tile.polygons.size(); ++i) {
            if (regions[i] != s->reg && regions[i] != RC_MULTIPLE_REGS) continue;
            const Vec3Mm q = tile.nearest_on(tile.polygons[i], at);
            if (regions[i] == RC_MULTIPLE_REGS && std::llabs(q.y - at.y) > kP.max_climb_cells * kCh) continue;
            const std::int64_t d = (q.x - at.x) * (q.x - at.x) + (q.z - at.z) * (q.z - at.z);
            if (d >= nearest) continue;
            nearest = d;
            polygon = i;
        }
        if (polygon == tile.polygons.size()) return;
        tile.slopes.push_back({static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(z), side,
                               static_cast<std::int16_t>(f.y - kBelow), static_cast<std::int16_t>(other.y - kBelow),
                               static_cast<std::uint16_t>(polygon)});
    });
}

void take_over(const GroundField& field, rcCompactHeightfield& chf, const rcPolyMesh& mesh,
               const rcPolyMeshDetail& detail, WalkTile& tile) {
    std::vector<int> small_columns;
    const std::vector<const rcCompactSpan*> small = keep_small_slopes(field, chf, small_columns);
    const std::vector<std::uint8_t> layer_of = number_layers(chf, tile);
    tile.vertices.reserve(static_cast<std::size_t>(mesh.nverts));
    for (int i = 0; i < mesh.nverts; ++i) {
        const std::uint16_t* v = &mesh.verts[i * 3];
        tile.vertices.push_back({v[0], v[2], static_cast<std::int32_t>((v[1] - kBelow) * kCh)});
    }
    const auto mm = [](float cells) { return static_cast<std::int32_t>(std::lround(cells * static_cast<float>(kCs))); };
    for (int i = 0; i < mesh.npolys; ++i) {
        const std::uint16_t* p = &mesh.polys[i * 2 * mesh.nvp];
        WalkTile::Polygon out;
        out.area = static_cast<WalkArea>(mesh.areas[i] & (kGateBit - 1u));
        out.gate = (mesh.areas[i] & kGateBit) != 0u;
        while (out.vertices < mesh.nvp && p[out.vertices] != RC_MESH_NULL_IDX)
            ++out.vertices;
        for (std::size_t j = 0; j < out.vertices; ++j) {
            out.vertex[j] = p[j];
            out.neighbour[j] = p[static_cast<std::size_t>(mesh.nvp) + j];
        }
        const unsigned* m = &detail.meshes[i * 4];
        out.first_height = static_cast<std::uint32_t>(tile.heights.size());
        out.height_count = m[3];
        for (unsigned t = 0; t < m[3]; ++t) {
            std::array<WalkTile::Point, 3> triangle{};
            for (std::size_t k = 0; k < 3; ++k) {
                const float* v = &detail.verts[(m[0] + detail.tris[(m[2] + t) * 4u + k]) * 3u];
                // Recast puts these one level higher than the floor.
                triangle[k] = {mm(v[0]), mm(v[1]) - static_cast<std::int32_t>((kBelow + 1) * kCh), mm(v[2])};
            }
            tile.heights.push_back(triangle);
        }
        std::uint16_t region = mesh.regs[i];
        if (region == RC_MULTIPLE_REGS) {
            int x = 0, z = 0;
            for (std::size_t j = 0; j < out.vertices; ++j) {
                x += tile.vertices[out.vertex[j]].x;
                z += tile.vertices[out.vertex[j]].z;
            }
            const rcCompactSpan* s = floor_of(chf, tile, out, region, std::min(x / out.vertices, kInner - 1),
                                              std::min(z / out.vertices, kInner - 1));
            if (s != nullptr) region = s->reg;
        }
        out.layer = layer_of[region];
        if (out.layer == UINT8_MAX) out.area = WalkArea::None;
        tile.polygons.push_back(out);
        for (std::size_t j = 0; j < out.vertices; ++j) {
            if ((out.neighbour[j] & WalkTile::kBorderEdge) == 0u || out.neighbour[j] == WalkTile::kNoNeighbour)
                continue;
            add_border_edge(chf, mesh, static_cast<std::size_t>(i), j, static_cast<std::uint8_t>(out.neighbour[j] & 3u),
                            tile);
        }
    }
    std::vector<std::uint16_t> regions(mesh.regs, mesh.regs + mesh.npolys);
    for (const rcCompactSpan* s : small)
        regions.push_back(s->reg);
    add_small_slopes(chf, small, small_columns, layer_of, tile);
    add_slopes(field, chf, regions, tile);
}

} // namespace

std::shared_ptr<const WalkTile> build_walk_tile(ChunkCoord3D chunk, const WalkGround& ground, const WalkBuild& how) {
    auto tile = std::make_shared<WalkTile>();
    tile->chunk = chunk;
    const GroundField field(chunk, ground, how);
    if (field.stopped()) return nullptr;
    const std::vector<Floor>& floors = field.floors();
    if (how.floors_out != nullptr) {
        how.floors_out->assign(static_cast<std::size_t>(kInner) * kInner, {});
        for (int z = 0; z < kInner; ++z)
            for (int x = 0; x < kInner; ++x)
                for (int i = field.first(column_of(x + kBorder, z + kBorder));
                     i < field.first(column_of(x + kBorder, z + kBorder) + 1); ++i) {
                    const Floor& f = floors[static_cast<std::size_t>(i)];
                    (*how.floors_out)[static_cast<std::size_t>(z) * kInner + static_cast<std::size_t>(x)].push_back(
                        {static_cast<std::int16_t>(f.y - kBelow), static_cast<std::int16_t>(f.clear), f.area, f.gate});
                }
    }
    if (std::none_of(floors.begin(), floors.end(), [](const Floor& f) { return f.area != WalkArea::None; }))
        return tile;

    rcContext ctx(false);
    const std::unique_ptr<rcHeightfield, Freed<rcFreeHeightField>> hf(rcAllocHeightfield());
    const std::unique_ptr<rcCompactHeightfield, Freed<rcFreeCompactHeightfield>> chf(rcAllocCompactHeightfield());
    std::unique_ptr<rcContourSet, Freed<rcFreeContourSet>> contours(rcAllocContourSet());
    const std::unique_ptr<rcPolyMesh, Freed<rcFreePolyMesh>> mesh(rcAllocPolyMesh());
    const std::unique_ptr<rcPolyMeshDetail, Freed<rcFreePolyMeshDetail>> detail(rcAllocPolyMeshDetail());
    if (!hf || !chf || !mesh || !detail) return nullptr;

    // One unit is a cell of 256 mm; a level of 128 mm is half of one.
    constexpr float kLevel = static_cast<float>(kCh) / static_cast<float>(kCs);
    const std::array<float, 3> low = {-static_cast<float>(kBorder), 0.0f, -static_cast<float>(kBorder)};
    const std::array<float, 3> high = {static_cast<float>(kInner + kBorder), static_cast<float>(kLevels) * kLevel,
                                       static_cast<float>(kInner + kBorder)};
    if (!rcCreateHeightfield(&ctx, *hf, kWidth, kWidth, low.data(), high.data(), 1.0f, kLevel)) return nullptr;
    for (int column = 0; column < kColumns; ++column) {
        int floor = field.first(column);
        for (int y = 0; y < kLevels;) {
            if (!field.solid(column, y)) {
                ++y;
                continue;
            }
            const int from = y;
            while (y < kLevels && field.solid(column, y))
                ++y;
            const std::uint8_t area =
                y < kLevels ? area_number(floors[static_cast<std::size_t>(floor++)]) : std::uint8_t{RC_NULL_AREA};
            if (!rcAddSpan(&ctx, *hf, column % kWidth, column / kWidth, static_cast<unsigned short>(from),
                           static_cast<unsigned short>(y), area, 1)) {
                return nullptr;
            }
        }
    }
    const auto build_contours = [&] {
        return contours && rcBuildContours(&ctx, *chf, kP.max_simplification_error, kP.max_edge_len_cells, *contours);
    };
    const float sample_error = static_cast<float>(kP.detail_sample_max_err_cells) * kLevel;
    if (!rcBuildCompactHeightfield(&ctx, kP.crawl_height_cells, kP.max_climb_cells, *hf, *chf) ||
        !rcBuildDistanceField(&ctx, *chf) ||
        !rcBuildRegions(&ctx, *chf, kBorder, kP.min_region_area_cells, kP.merge_region_area_cells) ||
        !build_contours()) {
        return nullptr;
    }
    while (give_away_tiny_regions(*chf, *contours)) {
        contours.reset(rcAllocContourSet());
        if (!build_contours()) return nullptr;
    }
    if (!match_common_edges(*contours) || !rcBuildPolyMesh(&ctx, *contours, kP.max_verts_per_poly, *mesh) ||
        !rcBuildPolyMeshDetail(&ctx, *mesh, *chf, static_cast<float>(kP.detail_sample_dist_cells), sample_error,
                               *detail)) {
        return nullptr;
    }
    take_over(field, *chf, *mesh, *detail, *tile);
    return tile;
}

Blake3Hash WalkTile::hash() const {
    std::vector<std::uint8_t> bytes;
    const auto put = [&bytes](std::int64_t v) {
        for (int i = 0; i < 4; ++i)
            bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(v) >> (8 * i)));
    };
    put(layers);
    put(regions_beyond_layers);
    for (const std::size_t n : {vertices.size(), polygons.size(), heights.size(), border.size(), slopes.size()})
        put(static_cast<std::int64_t>(n));
    for (const Vertex& v : vertices) {
        put(v.x);
        put(v.z);
        put(v.y_mm);
    }
    for (const Polygon& p : polygons) {
        put(p.vertices);
        put(p.layer);
        put(static_cast<std::int64_t>(p.area));
        put(p.gate ? 1 : 0);
        put(p.height_count);
        for (std::size_t i = 0; i < p.vertices; ++i) {
            put(p.vertex[i]);
            put(p.neighbour[i]);
        }
    }
    for (const auto& triangle : heights) {
        for (const Point& p : triangle) {
            put(p.x);
            put(p.y);
            put(p.z);
        }
    }
    for (const BorderEdge& e : border) {
        put(e.side);
        put(e.edge);
        put(e.polygon);
        put(e.from);
        for (const std::int16_t y : e.floors)
            put(y);
    }
    for (const Slope& s : slopes)
        for (const std::int64_t v : {std::int64_t{s.x}, std::int64_t{s.z}, std::int64_t{s.side}, std::int64_t{s.y},
                                     std::int64_t{s.other_y}, std::int64_t{s.polygon}})
            put(v);
    return blake3_hash(bytes);
}

} // namespace islwe::navigation
