#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace islwe::world::streaming {

inline constexpr std::size_t kMaxCachedChunkMeshes = 96;
inline constexpr std::size_t kMaxCachedChunkPlans = 320;

enum class StreamableKind : std::uint8_t {
    ChunkPlan = 0,
    ChunkMeshLod0 = 1,
    ChunkMeshLod1 = 2,
    SparseBricks = 3,
    NavTile = 4,
    ChunkMeshLod2 = 5,
};

struct PortalConnectivityMask {
    bool west{false};
    bool east{false};
    bool down{false};
    bool up{false};
    bool north{false};
    bool south{false};
};

enum class StreamState : std::uint8_t {
    Unrequested = 0,
    Queued = 1,
    Loading = 2,
    ReadyToCommit = 3,
    Resident = 4,
    Unloaded = 5,
};

struct StreamItemKey {
    StreamableKind kind{StreamableKind::ChunkMeshLod0};
    StableId region_id{};
    ChunkCoord3D chunk{};
    std::uint8_t lod{0};

    friend constexpr bool operator==(const StreamItemKey&, const StreamItemKey&) noexcept = default;
    friend constexpr auto operator<=>(const StreamItemKey&, const StreamItemKey&) noexcept = default;
};

struct PrefetchQuery {
    ChunkCoord3D origin_chunk{};
    float vel_x_mps{0.0f};
    float vel_y_mps{0.0f};
    float vel_z_mps{0.0f};
    int max_ahead_chunks{6};
    bool include_megachamber_lod1{true};
};

// Where the player is and looks: what lies there is loaded first (§7.4 #1).
struct StreamView {
    ChunkCoord3D chunk{};
    std::array<float, 3> in_chunk{0.5f, 0.5f, 0.5f}; // Place in that chunk, 0 to 1
    std::array<float, 3> look{};                     // Length 1, or 0 when it is not known: then all is in view
};

struct StreamSlot {
    StreamState state{StreamState::Unrequested};
    std::uint64_t last_touch_frame{0};
    std::uint64_t last_in_view_frame{0};
    bool pinned{false};
    std::size_t bytes_used{0};
};

// Asynchronous 3D StreamDirector state machine (§7.4)
class StreamDirector {
public:
    explicit StreamDirector(std::size_t max_meshes = kMaxCachedChunkMeshes,
                            std::size_t max_plans = kMaxCachedChunkPlans);

    void set_budgets(std::size_t max_meshes, std::size_t max_plans) noexcept {
        max_meshes_ = max_meshes;
        max_plans_ = max_plans;
    }
    [[nodiscard]] std::size_t max_meshes() const noexcept { return max_meshes_; }
    [[nodiscard]] std::size_t max_plans() const noexcept { return max_plans_; }

    void begin_frame(std::uint64_t frame_index); // Forgets what was let go of in the steps before
    void set_view(const StreamView& view);
    [[nodiscard]] bool in_view(ChunkCoord3D c) const noexcept;
    void request(const StreamItemKey& key, bool pin = false);
    void set_pinned(const StreamItemKey& key, bool pin);
    void touch(const StreamItemKey& key); // It is in use in this step.
    void invalidate(const StreamItemKey& key);
    void clear();

    // Transitions Queued -> Loading (returns keys ready for worker thread execution): plans, then LOD0, then what is
    // far; in each of them what is in view first, and then the nearest
    [[nodiscard]] std::vector<StreamItemKey> pop_queued(std::size_t max_batch);

    // Worker marks item Loading -> ReadyToCommit
    void mark_ready_to_commit(const StreamItemKey& key, std::size_t bytes_used);

    // Marks an already-built item directly Resident (e.g. synchronous teleport fill)
    void mark_resident(const StreamItemKey& key, std::size_t bytes_used, bool pin = false);

    // Main-thread barrier atomically promotes ReadyToCommit -> Resident
    std::size_t commit_barrier();

    // Projects 3D velocity up to 6 chunks ahead and queues LOD0/LOD1 items
    std::vector<StreamItemKey> prefetch(const PrefetchQuery& query);

    // Portal-aware velocity prefetch up to 6 chunks ahead following open chunk portals (§7.4, AP2-C18)
    std::vector<StreamItemKey>
    prefetch_portal_aware(const PrefetchQuery& query,
                          const std::function<PortalConnectivityMask(ChunkCoord3D)>& portal_fn,
                          bool include_lod2_shell = false);

    // Evicts non-pinned LRU items beyond budget, returning evicted keys
    std::vector<StreamItemKey> evict_to_budget();

    // The mesh of LOD2, or of LOD1 for one of LOD1, that can go for one in view: out of view for the longest time, and
    // for 30 steps at least
    [[nodiscard]] std::optional<StreamItemKey> out_of_view_for(StreamableKind kind) const;

    [[nodiscard]] bool requested_now(const StreamItemKey& key) const noexcept;
    [[nodiscard]] StreamState state_of(const StreamItemKey& key) const noexcept;
    [[nodiscard]] std::size_t resident_count(StreamableKind kind) const noexcept;
    [[nodiscard]] std::size_t total_evictions() const noexcept { return total_evictions_; }
    [[nodiscard]] std::size_t known() const noexcept { return slots_.size(); }

private:
    struct Turn {
        int turn;
        float distance2;
        std::pair<const StreamItemKey, StreamSlot>* item;
    };

    [[nodiscard]] float distance2(ChunkCoord3D c) const noexcept;
    void put_queued_in_order();

    StreamView view_{};
    std::size_t max_meshes_{kMaxCachedChunkMeshes};
    std::size_t max_plans_{kMaxCachedChunkPlans};
    std::uint64_t frame_{0};
    std::size_t total_evictions_{0};
    std::map<StreamItemKey, StreamSlot> slots_;
    std::vector<StreamItemKey> ready_to_commit_keys_;
    std::vector<Turn> turns_; // What was queued when it was last put in order, and the next of it
    std::size_t next_turn_{0};
    bool in_order_{false};
};

} // namespace islwe::world::streaming
