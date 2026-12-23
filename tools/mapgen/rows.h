#pragma once

#include "grid.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

namespace mapgen {

// Runs `work(first, last)` over ranges of rows on all processors. No row may
// depend on another.
template <typename Work> void run_for_rows(std::int32_t rows, Work work) {
    const auto threads =
        std::clamp(static_cast<std::int32_t>(std::thread::hardware_concurrency()), 1, rows);
    std::vector<std::thread> running;
    running.reserve(static_cast<std::size_t>(threads));
    for (std::int32_t thread = 0; thread < threads; ++thread) {
        const auto first = static_cast<std::int32_t>((std::int64_t{rows} * thread) / threads);
        const auto last = static_cast<std::int32_t>((std::int64_t{rows} * (thread + 1)) / threads);
        running.emplace_back([=] { work(first, last); });
    }
    for (std::thread& thread : running) {
        thread.join();
    }
}

// Runs `work(square)` for every square in the same way.
template <typename Work> void run_for_squares(const Grid& grid, Work work) {
    run_for_rows(grid.get_size(), [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t row = first; row < last; ++row) {
            for (std::int32_t column = 0; column < grid.get_size(); ++column) {
                work(grid.get_square(column, row));
            }
        }
    });
}

} // namespace mapgen
