// Work that splits into independent pieces, done on a few threads.
#pragma once

#include <atomic>
#include <cstddef>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace tessera::core {

// Calls work(index, worker) once for each index below `count`; the calling thread is worker 0.
// Returns when all are done. The first exception ends the rest early and is thrown on here.
template <class Work>
void parallelFor(size_t count, unsigned threads, Work&& work) {
    std::atomic<size_t> next{0};
    std::mutex          mutex;
    std::exception_ptr  error;
    auto const          run = [&](unsigned worker) {
        try {
            for (size_t k; (k = next.fetch_add(1)) < count;) work(k, worker);
        } catch (...) {
            next.store(count);
            std::lock_guard lock(mutex);
            if (!error) error = std::current_exception();
        }
    };
    {
        std::vector<std::jthread> pool;
        for (unsigned t = 1; t < threads && t < count; ++t) {
            try {
                pool.emplace_back(run, t);
            } catch (...) {
                break; // no more threads to be had: the ones there are do it
            }
        }
        run(0);
    }
    if (error) std::rethrow_exception(error);
}

} // namespace tessera::core
