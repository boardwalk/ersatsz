#pragma once

#include "chance/chance.h"
#include "world/position.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// The generator's grid: a power of two of squares each way over the whole
// world. It wraps at the edges, as the world does. Results may differ between
// machines, since only the finished map is shipped.
namespace mapgen {

// Squares are numbered row by row from the north-west.
using Index = std::uint32_t;

constexpr double kWorldMetres = double{world::kWorldSectors} * world::kSectorSize;

struct Step {
    std::int32_t east = 0;
    std::int32_t south = 0;
};
// Clockwise from the east. The first four reach each pair of neighbours once.
constexpr std::array<Step, 8> kRound = {
    Step{.east = 1, .south = 0},  Step{.east = 1, .south = 1},  Step{.east = 0, .south = 1},
    Step{.east = -1, .south = 1}, Step{.east = -1, .south = 0}, Step{.east = -1, .south = -1},
    Step{.east = 0, .south = -1}, Step{.east = 1, .south = -1},
};

class Grid {
public:
    Grid(std::int32_t across, std::uint64_t seed);

    // Squares each way.
    [[nodiscard]] std::int32_t get_size() const {
        return across_;
    }
    [[nodiscard]] std::size_t count() const {
        return static_cast<std::size_t>(across_) * static_cast<std::size_t>(across_);
    }
    // In metres.
    [[nodiscard]] float get_square_size() const {
        return square_;
    }

    // Wraps around the edges.
    [[nodiscard]] Index get_square(std::int32_t column, std::int32_t row) const {
        const auto mask = static_cast<std::uint32_t>(across_ - 1);
        return ((static_cast<std::uint32_t>(row) & mask) << bits_) |
               (static_cast<std::uint32_t>(column) & mask);
    }
    [[nodiscard]] std::int32_t get_column(Index square) const {
        return static_cast<std::int32_t>(square & static_cast<std::uint32_t>(across_ - 1));
    }
    [[nodiscard]] std::int32_t get_row(Index square) const {
        return static_cast<std::int32_t>(square >> bits_);
    }
    [[nodiscard]] Index get_neighbour(Index square, Step step) const {
        return get_square(get_column(square) + step.east, get_row(square) + step.south);
    }

    // Random from 0 up to 1, but always the same for a square and `which`.
    [[nodiscard]] float choose_fraction(Index square, std::uint64_t which) const {
        const std::uint64_t mixed =
            chance::scramble(seed_ ^ chance::scramble((which << 32U) | square));
        return static_cast<float>(mixed >> 40U) * (1.0F / 16777216.0F);
    }

    // The place of the square's water, in squares from the north-west corner.
    // See land::get_water_place.
    [[nodiscard]] float get_east(Index square) const;
    [[nodiscard]] float get_south(Index square) const;

    // In metres between the middles, the short way round the world.
    [[nodiscard]] float measure_distance(Index from, Index to) const;

private:
    std::int32_t across_;
    std::uint32_t bits_;
    float square_;
    std::uint64_t seed_;
};

} // namespace mapgen
