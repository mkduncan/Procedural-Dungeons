#pragma once

#include "game_hud.hpp"
#include "infinite_world.hpp"
#include "islwe/core/utf8_json.hpp"
#include "islwe/navigation/walk_mesh.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/renderer.hpp"
#include "light_tour.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// `--walk`: the game walks by itself, with the keys and the mouse of a player, through places that it has not seen, and
// counts what a player would notice. It looks at what was drawn and at the rock, not at the plans behind them.
namespace islwe::game {

// Something wrong that is put in on purpose, to see that the walk counts it
enum class WalkFault : std::uint8_t {
    None,
    TurnedBodies,  // People and animals are drawn a quarter turn from where they look.
    MissingChunk,  // The chunk around the player is not drawn for a second in every minute.
    WeakRoofs,     // Every roof that joins the world is too weak for its own weight.
    StoneInAir,    // A stone hangs in the air above the player, twice in a minute.
    PaperWall,     // A wall is drawn across the way, and is not there, once in a minute.
    UndrawnWall,   // The walls around the player are not drawn, for two seconds of each minute.
    JumpingBodies, // Bodies are drawn 0.4 m aside in one of three frames.
    LightInAir,    // A light from nothing shines before the eye, for two seconds of each minute.
};
[[nodiscard]] std::optional<WalkFault> parse_walk_fault(std::string_view name) noexcept;

struct WalkOptions {
    std::int64_t steps{72'000};       // An hour, at 20 steps in a second
    std::int64_t paced_steps{12'600}; // So many of them at the pace of the clock; then no mesh is waited for in vain
    std::int64_t paced_picture_every{100};
    std::int64_t picture_every{40};
    std::int64_t keep_picture_every{3'000};
    WalkFault fault{WalkFault::None};
    std::filesystem::path out_dir{"walk"}; // For the report and the pictures
    std::size_t ways_home{0}; // So many times it puts out the lamp and goes back to a lit room; then it ends
};

// A way back without the lamp
struct WayHome {
    Vec3Mm from{}, to{};
    double length_m{0.0};
    std::int64_t steps{0}, flares{0}, strikes{0}, blind_steps{0};
    bool arrived{false};
    std::string ended;
};

// The triangles of the mesh of one chunk, by cells of half a metre
class TriangleGrid {
public:
    TriangleGrid(const std::vector<render::GpuPresentationVertex>& vertices, const std::vector<std::uint32_t>& indices);
    // Where a line meets the first triangle, as a part of the line
    [[nodiscard]] std::optional<float> first_hit(const std::array<float, 3>& from,
                                                 const std::array<float, 3>& to) const;

private:
    static constexpr int kCells = 70; // With a metre around the chunk
    static constexpr float kCellM = 0.5f;
    static constexpr float kAroundM = 1.0f;
    [[nodiscard]] static int cell_of(float v) noexcept;
    [[nodiscard]] static constexpr std::size_t cell(int x, int y, int z) noexcept {
        return (static_cast<std::size_t>(x) * kCells + static_cast<std::size_t>(y)) * kCells +
               static_cast<std::size_t>(z);
    }
    std::vector<std::array<std::array<float, 3>, 3>> triangles_;
    std::vector<std::uint32_t> first_; // By cell, and the number of all
    std::vector<std::uint32_t> ids_;
};

class ScriptedWalk {
public:
    explicit ScriptedWalk(WalkOptions options);

    [[nodiscard]] bool done() const noexcept {
        return step_ >= options_.steps || (options_.ways_home > 0u && ways_home_.size() >= options_.ways_home);
    }
    [[nodiscard]] bool paced() const noexcept { return step_ < options_.paced_steps; }
    // At the pace of the clock: waits until the next step is due
    void keep_pace();
    // How long the world took for this step, without what is drawn and what is counted. `check_us` of it went to the
    // hash with which a build for tests checks itself once a second.
    void took(std::uint64_t us, std::uint64_t check_us);
    // What the player does in this step
    void steer(platform::InputState& in, const world::World& w, runtime::InfiniteWorldStreamer& streamer,
               PlayState& st);
    // After the step, before it is drawn
    // `echo_s`: how long the sound that the player hears takes to die away
    void after_step(world::World& w, runtime::InfiniteWorldStreamer& streamer, const PlayState& st, float echo_s);
    // One of the frames between two steps. `part` of the way to the step lies behind it.
    // `aspect`: how much wider than high the picture is
    void frame(float part, float aspect, render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer,
               const PlayState& st);
    [[nodiscard]] std::vector<runtime::DrawnBody>& bodies() noexcept { return bodies_; }
    [[nodiscard]] bool wants_picture() const noexcept;
    static constexpr float kViewOfDepth = 3.0f; // As F6 switches it on: the farther, the darker
    [[nodiscard]] std::filesystem::path picture_file() const { return options_.out_dir / "picture.bmp"; }
    [[nodiscard]] std::filesystem::path depth_file() const { return options_.out_dir / "depth.bmp"; }
    // Counts what these two files show
    void picture(runtime::InfiniteWorldStreamer& streamer);
    void end_step(const world::World& w, runtime::InfiniteWorldStreamer& streamer, const PlayState& st);
    // A report as JSON in the folder for it, and a short one on the screen
    [[nodiscard]] bool write_report(const Seed128& seed, std::string_view gpu, std::string_view tier) const;

private:
    static constexpr std::int64_t kDigs = 60;
    static constexpr std::int64_t kStepsOfFiveMinutes = 6'000;
    using Cell = std::tuple<std::int64_t, std::int64_t, std::int64_t>;

    // Counted once for the part at the pace of the clock and once for the rest
    struct Figures {
        std::int64_t steps{0}, frames{0};
        // Chunks in view without a mesh
        std::int64_t frames_with_missing{0};
        std::int64_t missing{0};           // Chunks, in all frames
        std::int64_t missing_waiting{0};   // Ready, and waits for its upload
        std::int64_t missing_in_work{0};   // A worker builds it
        std::int64_t missing_not_asked{0}; // Nobody does
        std::int64_t missing_around_player{0}, missing_west{0}, missing_east{0};
        std::int64_t vanished{0}; // It was there in the frame before
        std::int64_t longest_gap_frames{0};
        // Pictures
        std::int64_t pictures{0}, pictures_with_clear{0};
        std::int64_t clear_pixels{0}, pixels{0}, most_clear_pixels{0};
        std::int64_t rays{0}, rays_through_rock{0};
        double farthest_drawn_m{0.0}, farthest_seen_m{0.0};
        // Bodies
        std::int64_t body_steps{0}, body_steps_wrong{0}, unknown_body_steps{0};
        std::array<std::int64_t, 8> body_way{}, body_way_wrong{}; // To the north, the north-east, and so on
        std::array<std::int64_t, 7> body_error{};                 // To 10, 30, 60, 90, 120, 150, 180 degrees
        std::int64_t body_frames{0}, body_jumps{0};
        // The player against what is drawn
        std::map<std::string, std::int64_t> walked_through; // By what it was
        std::int64_t stopped_by_nothing{0};
        std::int64_t looks_around{0};
        std::map<std::string, std::int64_t> drawn_not_solid; // Places, by what is drawn there
        std::int64_t solid_not_drawn{0};
        std::int64_t deaths{0};
        // Point lights, in one of five steps
        std::int64_t lights{0}, lights_without_a_thing{0};
        std::int64_t lights_appeared{0}, lights_vanished{0}; // In view, from one frame to the next
    };
    [[nodiscard]] Figures& now() noexcept { return figures_[paced() ? 0u : 1u]; }

    [[nodiscard]] static double flat_m(Vec3Mm a, Vec3Mm b) noexcept {
        return std::hypot(static_cast<double>(a.x - b.x), static_cast<double>(a.z - b.z)) * 0.001;
    }
    [[nodiscard]] static constexpr ChunkCoord3D chunk_at(Vec3Mm p) noexcept {
        return {floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm), floor_div(p.z, kChunkExtentMm)};
    }
    [[nodiscard]] static Vec3Mm feet_of(Vec3Mm eye, const PlayState& st) noexcept {
        return {eye.x, eye.y - std::llround(static_cast<double>(st.fps_ctrl.eye_height_m) * 1000.0), eye.z};
    }
    [[nodiscard]] static Cell cell_of(Vec3Mm p) noexcept;

    // The player
    [[nodiscard]] bool goes_through_a_trap(const std::vector<Vec3Mm>& way) const;
    void plan_way(runtime::InfiniteWorldStreamer& streamer, Vec3Mm feet, float lamp_oil);
    [[nodiscard]] static constexpr bool gives_oil(runtime::InteractiveKind kind) noexcept {
        return kind == runtime::InteractiveKind::CollectibleOil || kind == runtime::InteractiveKind::HarvestableFlora;
    }
    bool use_what_is_near(const std::vector<runtime::WorldInteractiveEntity>& around, Vec3Mm eye, Vec3Mm feet,
                          const PlayState& st);
    void plan_dig(runtime::InfiniteWorldStreamer& streamer, Vec3Mm eye);
    [[nodiscard]] static int stance_at(const navigation::WalkMesh& mesh, Vec3Mm feet);
    static void turn(platform::InputState& in, const PlayState& st, float mouse_sens, float yaw, float pitch,
                     float most);
    [[nodiscard]] static float yaw_towards(Vec3Mm from, Vec3Mm to) noexcept;

    // Without the lamp
    [[nodiscard]] static double light_mlx(runtime::InfiniteWorldStreamer& streamer, Vec3Mm at);
    void maybe_go_home(runtime::InfiniteWorldStreamer& streamer, Vec3Mm feet, PlayState& st);
    [[nodiscard]] bool feels_its_way(platform::InputState& in, const config::InputBindings& bind, float sens,
                                     runtime::InfiniteWorldStreamer& streamer, PlayState& st, Vec3Mm eye, Vec3Mm feet);
    void end_way_home(PlayState& st, const std::string& how);
    [[nodiscard]] JsonValue ways_home_report() const;

    // What is counted
    void note(const std::string& kind, Vec3Mm at, std::string what);
    void count_falls(const world::World& w, runtime::InfiniteWorldStreamer& streamer);
    void count_heaps(runtime::InfiniteWorldStreamer& streamer);
    void count_things_in_air(runtime::InfiniteWorldStreamer& streamer, Vec3Mm eye);
    // Whether no rock lies between two places
    [[nodiscard]] static bool in_sight(runtime::InfiniteWorldStreamer& streamer, Vec3Mm from, Vec3Mm to);
    void count_people(runtime::InfiniteWorldStreamer& streamer, Vec3Mm eye);
    void feel_space(runtime::InfiniteWorldStreamer& streamer, Vec3Mm eye, float echo_s);
    void look_at_part(runtime::InfiniteWorldStreamer& streamer, ChunkCoord3D c,
                      const std::vector<std::array<float, 3>>& corners);
    void compare_solid_and_drawn(const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer,
                                 const PlayState& st);
    void count_light(const std::vector<std::uint8_t>& rgb, std::size_t width, std::size_t height);
    void count_lights_without_a_thing(const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer);
    void count_lights_that_come_and_go(const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer);
    void count_loose_parts(runtime::InfiniteWorldStreamer& streamer);
    [[nodiscard]] std::array<float, 3> towards(float across, float up) const noexcept;
    void leave_walls_out(runtime::InfiniteWorldStreamer& streamer, const PlayState& st);
    void put_in_fault(render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer, const PlayState& st);
    void count_bodies(float part, const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer);
    void look_for_chunks(const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer,
                         const PlayState& st);
    void count_chunks(const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer,
                      const PlayState& st);
    void count_obstacles(const render::RenderFrameDesc& frame, runtime::InfiniteWorldStreamer& streamer,
                         const PlayState& st);
    [[nodiscard]] const TriangleGrid* grid_of(const runtime::InfiniteWorldStreamer& streamer, ChunkCoord3D c);
    // Where a line meets what is drawn of the rock and of what belongs to it, in all chunks along the line
    struct MeshHit {
        bool known{true}; // Each of these chunks has its finest mesh
        std::optional<float> at;
    };
    [[nodiscard]] MeshHit mesh_hit(const runtime::InfiniteWorldStreamer& streamer, const std::array<float, 3>& from,
                                   const std::array<float, 3>& to);

    WalkOptions options_;
    std::array<Figures, 2> figures_{};
    std::int64_t step_{0}, frame_{0};
    std::uint64_t start_us_{0}, paced_end_us_{0}, due_us_{0};
    std::vector<std::array<std::uint64_t, 2>> took_us_; // For each five minutes, the steps and the hash of the build

    // The player
    std::vector<Vec3Mm> way_;
    std::size_t at_{0};
    std::optional<Vec3Mm> goal_;
    std::optional<StableId> lever_;
    std::set<Cell> visited_, given_up_;
    std::set<StableId> levers_tried_;
    std::set<ChunkCoord3D> chunks_seen_;
    std::int64_t look_left_{0}, goals_{0}, goals_given_up_{0}, goal_since_{0}, stuck_{0}, since_looked_back_{0},
        lost_{0};
    std::int64_t dig_left_{0}, digs_{0}, last_dig_step_{-1'000'000};
    float dig_yaw_{0.0f};
    std::set<std::pair<StableId, std::uint32_t>> used_; // People, plants and flasks
    std::pair<StableId, std::uint32_t> use_{};
    Vec3Mm use_at_{}, last_steer_eye_{};
    std::int64_t use_left_{0}, uses_{0}, hangs_{0}, hung_{0};
    std::int64_t steps_without_light_{0};
    Vec3Mm dig_at_{};
    Vec3Mm confined_at_{};
    std::int64_t confined_{0};  // For how many times ten seconds it has been there
    std::vector<Vec3Mm> traps_; // Where it did not get out
    std::size_t edits_before_{0};
    int stance_{0}, stance_hold_{0};
    bool wants_forward_{false}, was_dead_{false};
    Vec3Mm stuck_from_{}, last_eye_{}, first_eye_{}, second_ago_{};
    double length_m_{0.0}, farthest_m_{0.0};
    std::vector<Vec3Mm> lit_places_;
    std::optional<WayHome> home_;
    std::vector<WayHome> ways_home_;
    Vec3Mm seen_{};          // The farthest floor along the way that it has seen
    double seen_ahead_{0.0}; // So far it is along the way
    Vec3Mm unseen_{};        // The first floor behind it that it did not see
    double unseen_ahead_{0.0};
    int strike_wait_{0}; // Steps until it strikes or throws again
    bool throws_{false};
    std::uint32_t flares_before_{0};

    // What it met
    std::map<std::string, std::int64_t> chunks_by_kind_;
    std::set<std::pair<StableId, std::uint32_t>> persons_;
    std::map<std::string, std::int64_t> names_;
    std::set<std::string> sentences_;
    std::int64_t most_of_one_name_{0};
    struct Echo {
        std::int64_t looks{0};
        float least_s{1.0e9f}, most_s{0.0f};
    };
    std::array<Echo, 3> echo_{}; // In narrow places, in halls, and elsewhere
    double since_hall_m_{0.0}, longest_without_hall_m_{0.0}, before_first_hall_m_{-1.0};

    // With the lamp off
    std::int64_t lamp_off_since_{-1};
    struct Dark {
        std::int64_t step{0};
        Vec3Mm at{};
        double mean{0.0};      // Of 255
        double lit_share{0.0}; // Of the pixels that are not black
    };
    std::vector<Dark> dark_;
    ThingsThatShine things_that_shine_;
    struct LightThere {
        Vec3Mm at{};
        runtime::ShineOf of{};
        float candela{0.0f}; // Of the thing itself
        float share{1.0f};   // So much of that is in the picture
    };
    std::map<std::uint64_t, LightThere> lights_there_; // In the frame before
    std::array<float, 16> view_before_{};
    ChunkCoord3D origin_before_{};
    Vec3Mm eye_before_{};
    std::set<std::tuple<std::int64_t, std::int64_t, std::int64_t>> places_lit_by_nothing_; // In metres of the world

    // Rock and things
    struct SeenSpan {
        std::int64_t since{0};
        bool fallen{false};
    };
    std::map<StableId, SeenSpan> spans_;
    std::int64_t falls_at_once_{0}, falls_later_{0}, falls_by_player_{0};
    std::size_t heaps_{0};
    std::set<Cell> known_heaps_;
    std::int64_t heaps_in_air_{0}, loose_parts_{0};
    std::map<std::string, int> checks_in_air_;
    std::set<std::string> in_air_;
    std::map<std::string, std::int64_t> in_air_by_kind_;
    std::set<ChunkCoord3D> parts_looked_at_;
    std::shared_ptr<const runtime::ChunkMeshEntry> parts_of_; // The mesh whose parts were looked at last
    std::set<std::pair<bool, Cell>> parts_in_air_;            // Rock, or something else that is drawn
    std::int64_t rock_in_air_{0}, small_rock_in_air_{0}, last_stone_step_{-1'200};

    // Bodies
    struct Body {
        Vec3Mm pos{}, before{};
        std::int64_t step{-10};
        double drawn_x{0.0}, drawn_z{0.0}; // Middle of what is drawn, in metres of the world
        std::int64_t drawn_frame{-10};
    };
    std::map<std::pair<StableId, std::uint32_t>, Body> known_bodies_;
    std::vector<runtime::DrawnBody> bodies_;
    std::map<std::pair<runtime::InteractiveKind, std::uint8_t>, std::vector<std::array<double, 2>>> at_rest_;

    // Chunks
    struct SeenChunk {
        std::vector<std::array<float, 3>> towards;
        double distance_m{0.0};
    };
    std::map<ChunkCoord3D, SeenChunk> in_view_;
    std::set<ChunkCoord3D> drawn_before_;
    std::map<ChunkCoord3D, std::int64_t> missing_since_;
    std::int64_t complete_after_frames_{-1};
    double complete_after_s_{-1.0};

    // What is drawn around the player
    struct Grid {
        std::shared_ptr<const runtime::ChunkMeshEntry> mesh;
        std::unique_ptr<TriangleGrid> triangles;
    };
    std::map<ChunkCoord3D, Grid> grids_;
    std::optional<Vec3Mm> body_before_;
    std::set<std::pair<std::string, Cell>> places_walked_through_;
    std::set<Cell> places_stopped_;
    std::set<std::pair<bool, Cell>> places_not_alike_; // Solid and not drawn, or the other way round
    int still_{0};
    std::optional<Vec3Mm> fault_at_;
    std::shared_ptr<const runtime::ChunkMeshEntry> whole_mesh_, cut_mesh_; // Of the chunk whose walls are left out
    float fault_yaw_{0.0f};

    // The camera of the last frame
    std::array<float, 3> eye_{}, look_{}, right_{}, up_{};
    float tan_x_{1.0f}, tan_y_{1.0f};
    std::int64_t most_clear_kept_{0};

    std::vector<std::pair<std::int64_t, std::uint64_t>> memory_; // Step, bytes
    struct Note {
        std::int64_t step{0};
        std::string kind;
        Vec3Mm at{};
        std::string what;
    };
    std::vector<Note> notes_;
    std::map<std::string, std::int64_t> notes_by_kind_;
    std::vector<std::pair<std::int64_t, std::string>> states_; // Hash of the world at some steps
};

} // namespace islwe::game
