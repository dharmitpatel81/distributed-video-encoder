#pragma once

#include <algorithm>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

// Run indexed tasks with bounded concurrency. The caller keeps task data alive
// until this function returns; even failure waits for every active task to finish.
inline void run_chunk_workers(std::size_t count, int concurrency,
                              const std::function<void(std::size_t)>& task) {
    std::mutex mutex;
    std::condition_variable ready;
    std::queue<std::size_t> pending;
    bool closed = false;
    std::exception_ptr failure;
    std::vector<std::jthread> workers;

    auto work = [&] {
        try {
            for (;;) {
                std::size_t index;
                {
                    std::unique_lock lock(mutex);
                    // Waiting releases the lock. The predicate handles spurious
                    // wakeups and notifications another worker already consumed.
                    ready.wait(lock, [&] { return failure || closed || !pending.empty(); });
                    if (failure || pending.empty()) return;
                    index = pending.front();
                    pending.pop();
                }
                task(index);  // Never hold the queue lock while encoding.
            }
        } catch (...) {
            {
                std::lock_guard lock(mutex);
                if (!failure) failure = std::current_exception();
            }
            ready.notify_all();
        }
    };

    try {
        const auto worker_count = std::min(count, static_cast<std::size_t>(concurrency));
        workers.reserve(worker_count);
        for (std::size_t i = 0; i < worker_count; ++i) workers.emplace_back(work);
        {
            std::lock_guard lock(mutex);
            for (std::size_t i = 0; i < count; ++i) pending.push(i);
            closed = true;
        }
        ready.notify_all();
    } catch (...) {
        // Thread creation or queue allocation can fail too. Wake already-created
        // workers before jthread destruction joins them, avoiding a shutdown hang.
        {
            std::lock_guard lock(mutex);
            if (!failure) failure = std::current_exception();
            closed = true;
        }
        ready.notify_all();
    }
    workers.clear();  // jthread joins: an empty queue alone does not mean completion.
    if (failure) std::rethrow_exception(failure);
}
