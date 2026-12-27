// SPDX-License-Identifier: GPL-3.0-or-later
//
// Work shared among a few threads for the length of one call.
#pragma once

#include <cstddef>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace o1602::sim {

/// Runs `work` on `threads` threads, the calling one among them, and returns when all are done. An
/// exception in any of them (no memory) is thrown here afterwards instead of ending the program. The
/// work must share itself out, as by a common counter: with fewer threads to be had it runs on those.
template <typename Work>
void run_parallel(std::size_t threads, const Work& work) {
    std::mutex mutex;
    std::exception_ptr failed;
    const auto guarded = [&]() noexcept {
        try {
            work();
        } catch (...) {
            const std::lock_guard lock(mutex);
            failed = std::current_exception();
        }
    };
    std::vector<std::thread> helpers;
    try {
        for (std::size_t t = 1; t < threads; ++t) {
            helpers.emplace_back(guarded);
        }
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch)
        // No more threads or memory: those there are do the work.
    }
    guarded();
    for (std::thread& t : helpers) {
        t.join();
    }
    if (failed) {
        std::rethrow_exception(failed);
    }
}

}  // namespace o1602::sim
