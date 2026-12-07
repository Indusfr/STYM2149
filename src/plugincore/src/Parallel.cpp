// STYM2149 — plugincore: jobs split over the processor's cores
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "plugincore/Parallel.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace stym::plugin {

int parallelWorkers(size_t jobs) noexcept {
    const unsigned cores = std::thread::hardware_concurrency();
    const int spare = cores > 1 ? int(cores) - 1 : 1;
    return int(std::max<size_t>(1, std::min<size_t>({jobs, size_t(spare), 8})));
}

void parallelFor(size_t n, int workers, const std::function<void(size_t)>& fn) {
    if (n == 0) return;
    const size_t threads = std::clamp<size_t>(size_t(std::max(1, workers)), 1, n);
    std::atomic<size_t> next{0};
    std::atomic<bool> stop{false};
    std::exception_ptr error;
    std::mutex errorMutex;
    const auto run = [&] {
        for (size_t k; !stop.load(std::memory_order_relaxed) && (k = next.fetch_add(1)) < n;) {
            try {
                fn(k);
            } catch (...) {
                const std::lock_guard<std::mutex> lock(errorMutex);
                if (!error) error = std::current_exception();
                stop = true;
            }
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(threads - 1);
    for (size_t i = 1; i < threads; ++i) {
        try {
            pool.emplace_back(run);
        } catch (...) {
            break;  // no more threads to be had: those started and this one do the rest
        }
    }
    run();
    for (std::thread& t : pool) t.join();
    if (error) std::rethrow_exception(error);
}

}  // namespace stym::plugin
