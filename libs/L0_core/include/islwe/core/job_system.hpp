#pragma once

#include "islwe/core/types.hpp"

#include <atomic>
#include <concepts>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace islwe {

// Deterministic Worker Pool (§3.1) using std::jthread (when supported by stdlib), exception propagation & ordered
// commit
class JobSystem {
public:
    static constexpr std::uint32_t kMaxWorkers = 64u;

    // thread_count == 0 -> auto max(1u, min(8u, hardware_concurrency - 1)) (1 if hw <= 1)
    // thread_count == 1 -> synchronous deterministic single-threaded execution
    // thread_count > 1  -> clamped to kMaxWorkers
    // low_priority_workers == true lowers spawned worker threads below normal OS priority (Linux nice +10,
    // Windows THREAD_PRIORITY_BELOW_NORMAL) so background pools yield to the main simulation/commit thread.
    explicit JobSystem(std::uint32_t thread_count = 0, bool low_priority_workers = false);
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    [[nodiscard]] std::uint32_t worker_count() const noexcept { return worker_count_; }

    // Runs fn(index) for index in [0, count) with exact-once execution, propagating any thrown exception
    // after all worker threads exit cleanly. Optional CancellationToken skips unclaimed indices.
    void parallel_for_deterministic(std::size_t count, const std::function<void(std::size_t)>& fn,
                                    const CancellationToken* cancel = nullptr);

    // Parallel compute across workers followed by strict ascending-index commit on the calling thread (§3.1).
    template <typename ComputeFn, typename CommitFn>
        requires(!std::is_void_v<std::invoke_result_t<ComputeFn, std::size_t>>) &&
                std::invocable<CommitFn, std::size_t, std::invoke_result_t<ComputeFn, std::size_t>>
    void parallel_for_deterministic_commit(std::size_t count, ComputeFn&& compute_fn, CommitFn&& commit_fn,
                                           const CancellationToken* cancel = nullptr) {
        if (count == 0u) return;
        using Output = std::invoke_result_t<ComputeFn, std::size_t>;
        std::vector<std::optional<Output>> outputs(count);
        parallel_for_deterministic(
            count,
            [&](std::size_t idx) {
                if (cancel && cancel->stop_requested()) return;
                outputs[idx].emplace(compute_fn(idx));
            },
            cancel);
        {
            ScopedDeterministicFp commit_fp_guard;
            for (std::size_t i = 0; i < count; ++i) {
                if (outputs[i].has_value()) {
                    commit_fn(i, std::move(*outputs[i]));
                }
            }
        }
    }

    // Spec §3.1 2-stage deterministic overload (eval_fn(i) -> slot[i], commit_fn(i, slot[i]) in ascending order).
    template <typename ComputeFn, typename CommitFn>
        requires(!std::is_void_v<std::invoke_result_t<ComputeFn, std::size_t>>) &&
                std::invocable<CommitFn, std::size_t, std::invoke_result_t<ComputeFn, std::size_t>>
    void parallel_for_deterministic(std::size_t count, ComputeFn&& eval_fn, CommitFn&& commit_fn,
                                    const CancellationToken* cancel = nullptr) {
        parallel_for_deterministic_commit(count, std::forward<ComputeFn>(eval_fn), std::forward<CommitFn>(commit_fn),
                                          cancel);
    }

    // Enqueue a background task (runs immediately inline if worker_count_ == 1).
    void enqueue(std::function<void()> task);

    // Wait until all queued background tasks finish.
    void wait_idle();

    // Non-authoritative telemetry count of multi-worker parallel_for_deterministic dispatches.
    [[nodiscard]] std::uint64_t parallel_dispatches() const noexcept {
        return parallel_dispatches_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] static std::uint32_t default_worker_count() noexcept;

private:
#if defined(__cpp_lib_jthread)
    void worker_loop(std::stop_token st);
#else
    void worker_loop();
#endif

    std::uint32_t worker_count_{1};
    std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable idle_cv_;
    std::deque<std::function<void()>> queue_;
    std::size_t active_tasks_{0};
    std::atomic<std::uint64_t> parallel_dispatches_{0};
    std::atomic<std::uint64_t> unhandled_exceptions_{0};
    bool stopping_{false};
    bool low_priority_workers_{false};
#if defined(__cpp_lib_jthread)
    std::vector<std::jthread> workers_;
#else
    std::vector<std::thread> workers_;
#endif
};

} // namespace islwe
