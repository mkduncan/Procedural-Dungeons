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
            workers_.emplace_back([this](std::stop_token st) { worker_loop(st); });
        }
    }
}

JobSystem::~JobSystem() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stopping_ = true;
    }
    for (auto& w : workers_) w.request_stop();
    cv_.notify_all();
    workers_.clear();
}

void JobSystem::worker_loop(std::stop_token st) {
    ScopedDeterministicFp fp_guard;
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait(lk, st, [this]() { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stopping_ || st.stop_requested()) return;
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
        for (std::size_t i = 0; i < count; ++i) fn(i);
        return;
    }

    std::atomic<std::size_t> next_index{0};
    std::atomic<std::size_t> remaining{worker_count_};
    std::mutex done_mtx;
    std::condition_variable done_cv;

    const std::size_t num_workers = std::min<std::size_t>(worker_count_, count);
    remaining.store(num_workers, std::memory_order_relaxed);

    for (std::size_t w = 0; w < num_workers; ++w) {
        enqueue([&]() {
            ScopedDeterministicFp fp_guard;
            for (;;) {
                const std::size_t idx = next_index.fetch_add(1, std::memory_order_relaxed);
                if (idx >= count) break;
                fn(idx);
            }
            if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lk(done_mtx);
                done_cv.notify_one();
            }
        });
    }

    std::unique_lock<std::mutex> lk(done_mtx);
    done_cv.wait(lk, [&]() { return remaining.load(std::memory_order_acquire) == 0; });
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
