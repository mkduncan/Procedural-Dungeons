#include "islwe/core/job_system.hpp"

#include <algorithm>
#include <memory>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <sys/resource.h>
#endif

namespace islwe {

std::uint32_t JobSystem::default_worker_count() noexcept {
    const unsigned hw = std::thread::hardware_concurrency();
    if (hw <= 1u) return 1u;
    return std::max<std::uint32_t>(1u, std::min<std::uint32_t>(8u, hw - 1u));
}

JobSystem::JobSystem(std::uint32_t thread_count, bool low_priority_workers)
    : low_priority_workers_(low_priority_workers) {
    worker_count_ =
        (thread_count == 0u) ? default_worker_count() : std::clamp<std::uint32_t>(thread_count, 1u, kMaxWorkers);
    if (worker_count_ > 1u) {
        workers_.reserve(worker_count_);
        for (std::uint32_t i = 0; i < worker_count_; ++i) {
#if defined(__cpp_lib_jthread)
            workers_.emplace_back([this](std::stop_token st) { worker_loop(st); });
#else
            workers_.emplace_back([this]() { worker_loop(); });
#endif
        }
    }
}

JobSystem::~JobSystem() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stopping_ = true;
    }
#if defined(__cpp_lib_jthread)
    for (auto& w : workers_) {
        w.request_stop();
    }
    cv_.notify_all();
    workers_.clear(); // std::jthread joins automatically
#else
    cv_.notify_all();
    for (auto& w : workers_) {
        if (w.joinable()) w.join();
    }
    workers_.clear();
#endif
}

#if defined(__cpp_lib_jthread)
void JobSystem::worker_loop(std::stop_token st) {
    auto stop_requested = [this, &st]() noexcept { return stopping_ || st.stop_requested(); };
#else
void JobSystem::worker_loop() {
    auto stop_requested = [this]() noexcept { return stopping_; };
#endif
    ScopedDeterministicFp fp_guard;
    if (low_priority_workers_) {
#if defined(_WIN32)
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#elif defined(__linux__)
        errno = 0;
        const int cur_nice = ::getpriority(PRIO_PROCESS, 0);
        const int base_nice = (cur_nice == -1 && errno != 0) ? 0 : cur_nice;
        const int target_nice = std::min(19, base_nice + 10);
        (void)::setpriority(PRIO_PROCESS, 0, target_nice);
#endif
    }
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait(lk, [&]() { return stop_requested() || !queue_.empty(); });
            if (queue_.empty()) {
                if (stop_requested()) return;
                continue;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
            ++active_tasks_;
        }
        try {
            ScopedDeterministicFp task_fp_guard;
            if (task) task();
        } catch (...) {
            // Unhandled background task exception must never terminate the worker thread or wedge wait_idle()
            unhandled_exceptions_.fetch_add(1u, std::memory_order_relaxed);
        }
        {
            std::lock_guard<std::mutex> lk(mutex_);
            --active_tasks_;
            if (queue_.empty() && active_tasks_ == 0u) {
                idle_cv_.notify_all();
            }
        }
    }
}

void JobSystem::parallel_for_deterministic(std::size_t count, const std::function<void(std::size_t)>& fn,
                                           const CancellationToken* cancel) {
    if (count == 0u) return;
    if (worker_count_ <= 1u || count == 1u) {
        ScopedDeterministicFp fp_guard;
        for (std::size_t i = 0; i < count; ++i) {
            if (cancel && cancel->stop_requested()) break;
            fn(i);
        }
        return;
    }

    parallel_dispatches_.fetch_add(1u, std::memory_order_relaxed);
    const std::size_t num_workers = std::min<std::size_t>(worker_count_, count);
    const std::size_t helper_tasks = (num_workers > 1u) ? (num_workers - 1u) : 0u;

    // Heap-owned batch state prevents dangling stack references on exception unwinding and lets the
    // caller return immediately without waiting for unstarted queued helper lambdas (Part A §2).
    constexpr std::uint64_t kClosed = 1ull << 63u;
    struct BatchState {
        std::atomic<std::uint64_t> gate{0u}; // bit 63 = closed; bits 0..62 = active helper count
        std::atomic<std::size_t> next_index{0};
        std::atomic<bool> failed{false};
        std::mutex exc_mtx;
        std::exception_ptr first_exc;
        std::mutex done_mtx;
        std::condition_variable done_cv;
        std::size_t count{0};
        const std::function<void(std::size_t)>* fn{nullptr};
        const CancellationToken* cancel{nullptr};

        void run_slice() noexcept {
            ScopedDeterministicFp fp_guard;
            for (;;) {
                if (failed.load(std::memory_order_acquire)) break;
                if (cancel && cancel->stop_requested()) break;
                const std::size_t idx = next_index.fetch_add(1u, std::memory_order_relaxed);
                if (idx >= count) break;
                try {
                    (*fn)(idx);
                } catch (...) {
                    failed.store(true, std::memory_order_release);
                    std::lock_guard<std::mutex> elk(exc_mtx);
                    if (!first_exc) first_exc = std::current_exception();
                    break;
                }
            }
        }
    };

    auto state = std::make_shared<BatchState>();
    state->count = count;
    state->fn = &fn;
    state->cancel = cancel;

    for (std::size_t w = 0; w < helper_tasks; ++w) {
        enqueue([state]() {
            std::uint64_t g = state->gate.load(std::memory_order_acquire);
            for (;;) {
                if ((g & kClosed) != 0u) return;
                if (state->gate.compare_exchange_weak(g, g + 1u, std::memory_order_acq_rel, std::memory_order_acquire))
                    break;
            }
            state->run_slice();
            const std::uint64_t prev = state->gate.fetch_sub(1u, std::memory_order_acq_rel);
            if ((prev & kClosed) != 0u && (prev & ~kClosed) == 1u) {
                std::lock_guard<std::mutex> lk(state->done_mtx);
                state->done_cv.notify_one();
            }
        });
    }

    // Calling thread participates directly in work-stealing loop
    state->run_slice();

    // Seal gate so queued-but-unstarted helpers return immediately without stalling the caller,
    // while still waiting for any helper that already entered run_slice() before kClosed.
    if (helper_tasks > 0u) {
        const std::uint64_t prev = state->gate.fetch_or(kClosed, std::memory_order_acq_rel);
        if ((prev & ~kClosed) != 0u) {
            std::unique_lock<std::mutex> lk(state->done_mtx);
            state->done_cv.wait(lk, [&]() { return (state->gate.load(std::memory_order_acquire) & ~kClosed) == 0u; });
        }
    }

    if (state->first_exc) {
        std::rethrow_exception(state->first_exc);
    }
}

void JobSystem::enqueue(std::function<void()> task) {
    if (worker_count_ <= 1u) {
        ScopedDeterministicFp fp_guard;
        if (task) task();
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (stopping_) return;
        queue_.push_back(std::move(task));
    }
    cv_.notify_one();
}

void JobSystem::wait_idle() {
    if (worker_count_ <= 1u) return;
    std::unique_lock<std::mutex> lk(mutex_);
    idle_cv_.wait(lk, [this]() { return queue_.empty() && active_tasks_ == 0u; });
}

} // namespace islwe
