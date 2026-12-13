#pragma once

#include "mapgen/grid.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

namespace mapgen {

// Runs `work(first, last)` over the rows from nothing up to `rows`, shared
// out between the machine's processors. Only for work where no row depends
// on another, so that the answer is the same however it is shared out.
template <typename Work> void for_rows(std::int32_t rows, Work work) {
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

// Runs `work(square)` for every square of the grid, shared out likewise, and
// likewise only for work where no square depends on another.
template <typename Work> void for_squares(const Grid& grid, Work work) {
    for_rows(grid.across(), [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t row = first; row < last; ++row) {
            for (std::int32_t column = 0; column < grid.across(); ++column) {
                work(grid.at(column, row));
            }
        }
    });
}

} // namespace mapgen
