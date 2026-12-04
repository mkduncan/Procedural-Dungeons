#pragma once

#include "islwe/core/types.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

namespace islwe {

// Deterministic Worker Pool (§3.1)
class JobSystem {
public:
    // thread_count == 0 -> auto max(1u, min(8u, hardware_concurrency - 1))
    // thread_count == 1 -> synchronous deterministic single-threaded execution
    explicit JobSystem(std::uint32_t thread_count = 0);
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    [[nodiscard]] std::uint32_t worker_count() const noexcept { return worker_count_; }

    // Runs fn(index) for index in [0, count), committing deterministic work indices before returning.
    void parallel_for_deterministic(std::size_t count, const std::function<void(std::size_t)>& fn);

    // Enqueue a background task (runs immediately inline if worker_count_ == 1).
    void enqueue(std::function<void()> task);

    // Wait until all queued background tasks finish.
    void wait_idle();

    [[nodiscard]] static std::uint32_t default_worker_count() noexcept;

private:
    void worker_loop(std::stop_token st);

    std::uint32_t worker_count_{1};
    std::mutex mutex_;
    std::condition_variable_any cv_;
    std::condition_variable idle_cv_;
    std::deque<std::function<void()>> queue_;
    std::size_t active_tasks_{0};
    bool stopping_{false};
    std::vector<std::jthread> workers_;
};

} // namespace islwe
