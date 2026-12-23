#pragma once

#include "chance/chance.h"
#include "world/position.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// The grid the map is worked out on: squares covering the whole world, the
// same number each way, a power of two. The grid meets itself at its edges,
// east to west and north to south, as the world does.
//
// Nothing here ships, and none of it has to come out the same on every
// machine: only the map that is written at the end is kept.
namespace mapgen {

// A square of the grid, counted row by row from the north-west.
using Index = std::uint32_t;

constexpr double kWorldMetres = double{world::kWorldSectors} * world::kSectorSize;

// A step from a square to one of the eight round it.
struct Step {
    std::int32_t east = 0;
    std::int32_t south = 0;
};
// East first, then round by the south. The first four are half of them: each
// pair of neighbours is one of these steps from one of the two.
constexpr std::array<Step, 8> kRound = {
    Step{.east = 1, .south = 0},  Step{.east = 1, .south = 1},  Step{.east = 0, .south = 1},
    Step{.east = -1, .south = 1}, Step{.east = -1, .south = 0}, Step{.east = -1, .south = -1},
    Step{.east = 0, .south = -1}, Step{.east = 1, .south = -1},
};

class Grid {
public:
    Grid(std::int32_t across, std::uint64_t seed);

    [[nodiscard]] std::int32_t across() const {
        return across_;
    }
    [[nodiscard]] std::size_t count() const {
        return static_cast<std::size_t>(across_) * static_cast<std::size_t>(across_);
    }
    // How many metres a square is across.
    [[nodiscard]] float square() const {
        return square_;
    }

    // The square at a column and row, which may be off the edge: they wrap.
    [[nodiscard]] Index at(std::int32_t column, std::int32_t row) const {
        const auto mask = static_cast<std::uint32_t>(across_ - 1);
        return ((static_cast<std::uint32_t>(row) & mask) << bits_) |
               (static_cast<std::uint32_t>(column) & mask);
    }
    [[nodiscard]] std::int32_t column(Index square) const {
        return static_cast<std::int32_t>(square & static_cast<std::uint32_t>(across_ - 1));
    }
    [[nodiscard]] std::int32_t row(Index square) const {
        return static_cast<std::int32_t>(square >> bits_);
    }
    [[nodiscard]] Index beside(Index square, Step step) const {
        return at(column(square) + step.east, row(square) + step.south);
    }

    // A number for each square that looks random and is always the same: at
    // least nothing and less than one. `which` picks one of several.
    [[nodiscard]] float chance(Index square, std::uint64_t which) const {
        const std::uint64_t mixed =
            chance::scramble(seed_ ^ chance::scramble((which << 32U) | square));
        return static_cast<float>(mixed >> 40U) * (1.0F / 16777216.0F);
    }

    // Where the water of a square is, as the map and the game have it: see
    // land::get_water_place. In squares east and south of the grid's north-west
    // corner.
    [[nodiscard]] float east(Index square) const;
    [[nodiscard]] float south(Index square) const;

    // How many metres it is between the middles of two squares, the short
    // way round the world.
    [[nodiscard]] float apart(Index from, Index to) const;

private:
    std::int32_t across_;
    std::uint32_t bits_;
    float square_;
    std::uint64_t seed_;
};

} // namespace mapgen
