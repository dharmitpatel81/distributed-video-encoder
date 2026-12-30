#include "chunk_workers.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <latch>
#include <stdexcept>

int main() {
    // A rendezvous proves two workers actually overlap. Force task 1 to finish
    // before task 0, rather than relying on machine speed to reorder completion.
    std::latch started(2);
    std::latch second_finished(1);
    std::atomic<int> active{0}, peak{0}, completed{0};
    std::vector<int> order;
    std::mutex order_mutex;
    run_chunk_workers(4, 2, [&](std::size_t index) {
        const int current = ++active;
        int previous = peak.load();
        while (previous < current && !peak.compare_exchange_weak(previous, current)) {}
        if (index < 2) {
            started.count_down();
            started.wait();
            if (index == 0) second_finished.wait();
        }
        {
            std::lock_guard lock(order_mutex);
            order.push_back(static_cast<int>(index));
        }
        if (index == 1) second_finished.count_down();
        --active;
        ++completed;
    });
    assert(peak == 2 && active == 0 && completed == 4 && order.front() == 1);

    std::latch both_running(2);
    std::atomic<bool> finished{false};
    bool caught = false;
    try {
        run_chunk_workers(10, 2, [&](std::size_t index) {
            assert(index < 2);  // Pending tasks must not run after the failure.
            both_running.count_down();
            both_running.wait();
            if (index == 0) throw std::runtime_error("injected failure");
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            finished = true;
        });
    } catch (const std::runtime_error&) {
        caught = true;
    }
    assert(caught && finished);  // Caller can safely clean up only after this point.
    run_chunk_workers(0, 2, [](std::size_t) { assert(false); });
}
