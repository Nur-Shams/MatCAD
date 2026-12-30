#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace matcad {

/// Persistent C++20 worker pool for zero-spawn-overhead parallel mesh, BVH, and culling ops.
class ThreadPool {
public:
    explicit ThreadPool(size_t worker_count = 0);
    ~ThreadPool();

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    static ThreadPool& global();

    size_t worker_count() const { return workers_.size(); }

    /// Runs `fn(begin, end)` across disjoint subranges covering `[0, count)`.
    /// Falls back inline when `count < min_grain`, when running inside a worker thread,
    /// or when no background workers are active.
    template <typename Fn>
    void parallel_for(size_t count, size_t min_grain, Fn&& fn) {
        if (count == 0) return;
        const size_t n_threads = workers_.size();
        if (n_threads <= 1 || count < std::max<size_t>(min_grain, 1) || in_worker_thread()) {
            fn(static_cast<size_t>(0), count);
            return;
        }

        const size_t grain = std::max<size_t>(min_grain, 1);
        const size_t max_tasks = std::min(n_threads, (count + grain - 1) / grain);
        if (max_tasks <= 1) {
            fn(static_cast<size_t>(0), count);
            return;
        }

        const size_t chunk = (count + max_tasks - 1) / max_tasks;
        std::atomic<size_t> remaining{max_tasks - 1};
        std::mutex done_mtx;
        std::condition_variable done_cv;
        std::mutex err_mtx;
        std::exception_ptr first_err = nullptr;

        auto run_chunk = [&](size_t begin, size_t end) {
            try {
                fn(begin, end);
            } catch (...) {
                std::lock_guard<std::mutex> elock(err_mtx);
                if (!first_err) first_err = std::current_exception();
            }
        };

        // Enqueue (max_tasks - 1) chunks to background workers; run chunk 0 on calling thread.
        {
            std::lock_guard<std::mutex> lock(queue_mtx_);
            for (size_t t = 1; t < max_tasks; ++t) {
                const size_t begin = t * chunk;
                if (begin >= count) {
                    remaining.fetch_sub(1, std::memory_order_acq_rel);
                    continue;
                }
                const size_t end = std::min(begin + chunk, count);
                tasks_.push([&, begin, end]() {
                    run_chunk(begin, end);
                    if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                        std::lock_guard<std::mutex> dlock(done_mtx);
                        done_cv.notify_one();
                    }
                });
            }
        }
        queue_cv_.notify_all();

        run_chunk(0, std::min(chunk, count));

        if (remaining.load(std::memory_order_acquire) > 0) {
            std::unique_lock<std::mutex> dlock(done_mtx);
            done_cv.wait(dlock, [&]() { return remaining.load(std::memory_order_acquire) == 0; });
        }

        if (first_err) {
            std::rethrow_exception(first_err);
        }
    }

private:
    static bool in_worker_thread();
    void worker_loop();

    std::vector<std::thread> workers_;
    std::mutex queue_mtx_;
    std::condition_variable queue_cv_;
    std::queue<std::function<void()>> tasks_;
    bool stop_ = false;
};

} // namespace matcad
