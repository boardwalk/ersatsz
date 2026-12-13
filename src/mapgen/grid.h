#pragma once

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

// A number that looks random, from one that does not.
[[nodiscard]] constexpr std::uint64_t scrambled(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

// Numbers that look random, one after another, the same every time for the
// same seed.
struct Random {
    std::uint64_t state = 0;

    std::uint64_t next() {
        state += 0x9e3779b97f4a7c15ULL;
        return scrambled(state);
    }
    // At least nothing and less than one.
    float unit() {
        return static_cast<float>(next() >> 40U) * (1.0F / 16777216.0F);
    }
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
        const std::uint64_t mixed = scrambled(seed_ ^ scrambled((which << 32U) | square));
        return static_cast<float>(mixed >> 40U) * (1.0F / 16777216.0F);
    }

    // Each square has a point where a river through it is put, up to 0.2 of
    // a square off its middle each way, so that rivers do not come out as
    // rows of dots on a grid. This is where the point is, in squares east
    // and south of the grid's north-west corner.
    //
    // It has to be less than a quarter of a square. Two streams between
    // neighbouring squares that have no square in common, and are not the
    // two that run corner to corner across the same four, pass at least
    // 0.7 of a square apart when drawn between middles; with points this
    // near the middles they still cannot touch.
    [[nodiscard]] float east(Index square) const {
        return static_cast<float>(column(square)) + 0.3F + (0.4F * chance(square, 1));
    }
    [[nodiscard]] float south(Index square) const {
        return static_cast<float>(row(square)) + 0.3F + (0.4F * chance(square, 2));
    }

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
