#pragma once

#include <Aether/Core/Platform.h>

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace aether {

/// Small reusable worker pool for asynchronous engine work. shutdown() stops
/// accepting new work but drains already-queued jobs before joining workers.
/// Jobs should capture owned state (or otherwise guarantee lifetime) because
/// queued work may execute after submit() returns.
class JobSystem {
public:
    explicit JobSystem(usize worker_count = 0) {
        if (worker_count == 0) {
            worker_count = std::thread::hardware_concurrency();
            if (worker_count == 0) worker_count = 1;
            worker_count = std::min<usize>(worker_count, 16);
        }
        worker_count_ = worker_count;
        workers_.reserve(worker_count);
        try {
            for (usize i = 0; i < worker_count; ++i) {
                workers_.emplace_back([this] { worker_loop(); });
            }
        } catch (...) {
            shutdown();
            throw;
        }
    }

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    ~JobSystem() { shutdown(); }

    template <typename Function, typename... Args>
    auto submit(Function&& function, Args&&... args)
        -> std::future<std::invoke_result_t<Function, Args...>> {
        using Result = std::invoke_result_t<std::decay_t<Function>, std::decay_t<Args>...>;
        auto task = std::make_shared<std::packaged_task<Result()>>(
            [fn = std::forward<Function>(function),
             ... captured = std::forward<Args>(args)]() mutable -> Result {
                return std::invoke(std::move(fn), std::move(captured)...);
            });
        std::future<Result> result = task->get_future();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) throw std::runtime_error("JobSystem is shutting down");
            queue_.emplace_back([task] { (*task)(); });
            ++pending_;
        }
        work_available_.notify_one();
        return result;
    }

    /// Waits until all submitted jobs have completed. Must not be called from
    /// one of this system's own worker threads.
    void wait_idle() {
        std::unique_lock<std::mutex> lock(mutex_);
        idle_.wait(lock, [this] { return pending_ == 0; });
    }

    /// Idempotently stop accepting jobs, finish queued work, and join workers.
    void shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) return;
            stopping_ = true;
        }
        work_available_.notify_all();
        for (std::thread& worker : workers_) {
            if (worker.joinable()) worker.join();
        }
        workers_.clear();
    }

    usize worker_count() const { return worker_count_; }

    usize pending_count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return pending_;
    }

private:
    void worker_loop() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                work_available_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
                if (stopping_ && queue_.empty()) return;
                job = std::move(queue_.front());
                queue_.pop_front();
            }

            // packaged_task transports task exceptions through its future. The
            // guard also prevents a nonstandard task wrapper from killing a worker.
            try {
                job();
            } catch (...) {
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                --pending_;
                if (pending_ == 0) idle_.notify_all();
            }
        }
    }

    mutable std::mutex mutex_;
    std::condition_variable work_available_;
    std::condition_variable idle_;
    std::deque<std::function<void()>> queue_;
    std::vector<std::thread> workers_;
    usize pending_ = 0;
    usize worker_count_ = 0;
    bool stopping_ = false;
};

} // namespace aether
