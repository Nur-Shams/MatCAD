#include "matcad/thread_pool.hpp"

#include <algorithm>

namespace matcad {

namespace {
thread_local bool g_in_pool_worker = false;
}

bool ThreadPool::in_worker_thread() {
    return g_in_pool_worker;
}

ThreadPool::ThreadPool(size_t worker_count) {
    if (worker_count == 0) {
        const unsigned hw = std::thread::hardware_concurrency();
        worker_count = std::clamp<size_t>(hw == 0 ? 1u : hw, 1u, 16u);
    }
    if (worker_count <= 1) return;
    workers_.reserve(worker_count);
    for (size_t i = 0; i < worker_count; ++i) {
        workers_.emplace_back([this]() { worker_loop(); });
    }
}

ThreadPool::~ThreadPool() {
    {
        std::lock_guard<std::mutex> lock(queue_mtx_);
        stop_ = true;
    }
    queue_cv_.notify_all();
    for (auto& w : workers_) {
        if (w.joinable()) w.join();
    }
}

ThreadPool& ThreadPool::global() {
    static ThreadPool pool;
    return pool;
}

void ThreadPool::worker_loop() {
    g_in_pool_worker = true;
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(queue_mtx_);
            queue_cv_.wait(lock, [this]() { return stop_ || !tasks_.empty(); });
            if (stop_ && tasks_.empty()) break;
            task = std::move(tasks_.front());
            tasks_.pop();
        }
        task();
    }
    g_in_pool_worker = false;
}

} // namespace matcad
