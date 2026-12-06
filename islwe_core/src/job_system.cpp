#include "islwe/core/job_system.hpp"

#include <algorithm>

namespace islwe {

std::uint32_t JobSystem::default_worker_count() noexcept {
    const unsigned hw = std::thread::hardware_concurrency();
    if (hw <= 1u) return 1u;
    return std::max<std::uint32_t>(1u, std::min<std::uint32_t>(8u, hw - 1u));
}

JobSystem::JobSystem(std::uint32_t thread_count) {
    worker_count_ = (thread_count == 0u) ? default_worker_count() : std::min<std::uint32_t>(thread_count, 32u);
    if (worker_count_ > 1u) {
        workers_.reserve(worker_count_);
        for (std::uint32_t i = 0; i < worker_count_; ++i) {
            workers_.emplace_back([this]() { worker_loop(); });
        }
    }
}

JobSystem::~JobSystem() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stopping_ = true;
    }
    cv_.notify_all();
    for (auto& w : workers_) {
        if (w.joinable()) w.join();
    }
    workers_.clear();
}

void JobSystem::worker_loop() {
    ScopedDeterministicFp fp_guard;
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait(lk, [this]() { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stopping_) return;
                continue;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
            ++active_tasks_;
        }
        task();
        {
            std::lock_guard<std::mutex> lk(mutex_);
            --active_tasks_;
            if (queue_.empty() && active_tasks_ == 0) {
                idle_cv_.notify_all();
            }
        }
    }
}

void JobSystem::parallel_for_deterministic(std::size_t count, const std::function<void(std::size_t)>& fn) {
    if (count == 0) return;
    if (worker_count_ <= 1u || count == 1) {
        ScopedDeterministicFp fp_guard;
        for (std::size_t i = 0; i < count; ++i)
            fn(i);
        return;
    }

    std::atomic<std::size_t> next_index{0};
    const std::size_t num_workers = std::min<std::size_t>(worker_count_, count);
    const std::size_t helper_tasks = (num_workers > 1u) ? (num_workers - 1u) : 0u;

    std::size_t remaining = helper_tasks;
    std::mutex done_mtx;
    std::condition_variable done_cv;

    for (std::size_t w = 0; w < helper_tasks; ++w) {
        enqueue([&]() {
            ScopedDeterministicFp fp_guard;
            for (;;) {
                const std::size_t idx = next_index.fetch_add(1, std::memory_order_relaxed);
                if (idx >= count) break;
                fn(idx);
            }
            {
                std::lock_guard<std::mutex> lk(done_mtx);
                if (--remaining == 0u) {
                    done_cv.notify_one();
                }
            }
        });
    }

    // Calling thread participates directly in work-stealing loop to cut dispatch latency in half
    {
        ScopedDeterministicFp fp_guard;
        for (;;) {
            const std::size_t idx = next_index.fetch_add(1, std::memory_order_relaxed);
            if (idx >= count) break;
            fn(idx);
        }
    }

    if (helper_tasks > 0u) {
        std::unique_lock<std::mutex> lk(done_mtx);
        done_cv.wait(lk, [&]() { return remaining == 0u; });
    }
}

void JobSystem::enqueue(std::function<void()> task) {
    if (worker_count_ <= 1u) {
        ScopedDeterministicFp fp_guard;
        task();
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mutex_);
        queue_.push_back(std::move(task));
    }
    cv_.notify_one();
}

void JobSystem::wait_idle() {
    if (worker_count_ <= 1u) return;
    std::unique_lock<std::mutex> lk(mutex_);
    idle_cv_.wait(lk, [this]() { return queue_.empty() && active_tasks_ == 0; });
}

} // namespace islwe
