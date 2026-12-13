#include "mapgen/rain.h"

#include "mapgen/rows.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

namespace {

// How many squares across the rain is worked out on.
constexpr std::int32_t kCoarse = 512;

// How wet a latitude is whatever the land, in metres a year. `cold` is how
// far it is from the middle of the world to its edge, nothing to one.
float wet_latitude(float cold) {
    const float middle = cold / 0.17F;
    const float temperate = (cold - 0.58F) / 0.16F;
    return 0.55F + (1.7F * std::exp(-middle * middle)) + (0.55F * std::exp(-temperate * temperate));
}

// How much of the wind is from the west, the rest being from the east.
float from_west(float cold) {
    const float t = std::clamp((cold - 0.3F) / 0.08F, 0.0F, 1.0F);
    const float back = std::clamp((cold - 0.72F) / 0.08F, 0.0F, 1.0F);
    return t - back;
}

// The rain on one row from a wind along it. `step` is one for a wind from
// the west and minus one for a wind from the east.
void blow(std::span<const float> heights, float square, std::int32_t step, std::span<float> rain) {
    const auto across = static_cast<std::int32_t>(heights.size());
    // Wet air gets wetter over the sea and drier over land, over about this
    // many metres, and drier for about this many metres of climbing. It
    // goes a long way over level land, because most of what falls there
    // goes back up into the air.
    constexpr float kOverSea = 600'000.0F;
    constexpr float kOverLand = 7'000'000.0F;
    constexpr float kClimb = 2'200.0F;
    float wet = 0.5F;
    // Twice round, so that the air arrives at the start as it left the end.
    std::int32_t column = step > 0 ? 0 : across - 1;
    for (std::int32_t gone = 0; gone < across * 2; ++gone) {
        // How far the air has climbed in coming one square, taken over the
        // last few, since air does not follow every rise and dip.
        constexpr std::int32_t kFetch = 4;
        const std::int32_t before = (column - (step * kFetch) + (across * kFetch)) % across;
        const float height = std::max(heights[static_cast<std::size_t>(column)], 0.0F);
        const float climbed =
            (height - std::max(heights[static_cast<std::size_t>(before)], 0.0F)) / kFetch;
        if (heights[static_cast<std::size_t>(column)] <= 0) {
            wet += (1.0F - wet) * (1.0F - std::exp(-square / kOverSea));
            rain[static_cast<std::size_t>(column)] = wet;
        } else {
            // Air pushed up rains hard; air coming down hardly at all.
            const float pushed = std::clamp(1.0F + (350.0F * climbed / square), 0.4F, 3.0F);
            rain[static_cast<std::size_t>(column)] = wet * pushed;
            wet *= std::exp(-(square / kOverLand) - (std::max(climbed, 0.0F) / kClimb));
        }
        column = (column + step + across) % across;
    }
}

// A grid of coarse squares, the same number each way, that meets itself at
// its edges as the world does.
struct Coarse {
    std::int32_t across = 0;
    std::vector<float> values;

    explicit Coarse(std::int32_t squares)
        : across(squares),
          values(static_cast<std::size_t>(squares) * static_cast<std::size_t>(squares)) {}

    [[nodiscard]] std::size_t index(std::int32_t column, std::int32_t row) const {
        return (static_cast<std::size_t>((row + across) % across) *
                static_cast<std::size_t>(across)) +
               static_cast<std::size_t>((column + across) % across);
    }
    [[nodiscard]] float at(std::int32_t column, std::int32_t row) const {
        return values[index(column, row)];
    }
};

// The mean height of the ground under each coarse square.
Coarse mean_heights(const Grid& grid, std::span<const float> ground, std::int32_t across) {
    Coarse heights(across);
    const std::int32_t each = grid.across() / across;
    for_rows(across, [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t row = first; row < last; ++row) {
            for (std::int32_t column = 0; column < across; ++column) {
                float sum = 0;
                for (std::int32_t cell = 0; cell < each * each; ++cell) {
                    sum += ground[grid.at((column * each) + (cell % each),
                                          (row * each) + (cell / each))];
                }
                heights.values[heights.index(column, row)] = sum / static_cast<float>(each * each);
            }
        }
    });
    return heights;
}

// The rain each row gets from the winds along it.
Coarse blown(const Coarse& heights, float square) {
    Coarse rain(heights.across);
    const auto across = static_cast<std::size_t>(heights.across);
    for_rows(heights.across, [&](std::int32_t first, std::int32_t last) {
        std::vector<float> west(across);
        std::vector<float> east(across);
        for (std::int32_t row = first; row < last; ++row) {
            const std::size_t start = heights.index(0, row);
            const std::span<const float> line(&heights.values[start], across);
            blow(line, square, 1, west);
            blow(line, square, -1, east);
            const float cold =
                std::abs(((static_cast<float>(row) + 0.5F) / static_cast<float>(heights.across)) -
                         0.5F) *
                2.0F;
            const float share = from_west(cold);
            for (std::size_t column = 0; column < across; ++column) {
                rain.values[start + column] =
                    wet_latitude(cold) * ((share * west[column]) + ((1.0F - share) * east[column]));
            }
        }
    });
    return rain;
}

// Winds wander north and south, so the rain of one latitude is spread over
// those beside it, and a little along it too.
Coarse spread(const Coarse& rain) {
    Coarse wide(rain.across);
    constexpr std::int32_t kNorth = 4;
    constexpr std::int32_t kAlong = 2;
    for_rows(rain.across, [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t row = first; row < last; ++row) {
            for (std::int32_t column = 0; column < rain.across; ++column) {
                float sum = 0;
                float weight = 0;
                for (std::int32_t away = -kNorth; away <= kNorth; ++away) {
                    for (std::int32_t along = -kAlong; along <= kAlong; ++along) {
                        const auto share = static_cast<float>(kNorth + 1 - std::abs(away)) *
                                           static_cast<float>(kAlong + 1 - std::abs(along));
                        sum += share * rain.at(column + along, row + away);
                        weight += share;
                    }
                }
                wide.values[wide.index(column, row)] = sum / weight;
            }
        }
    });
    return wide;
}

} // namespace

std::vector<float> rainfall(const Grid& grid, std::span<const float> ground) {
    const std::int32_t across = std::min(kCoarse, grid.across());
    const std::int32_t squares = grid.across() / across;
    const auto each = static_cast<float>(squares);
    const Coarse rain = spread(blown(mean_heights(grid, ground, across), grid.square() * each));

    // Back onto the grid, smoothly from one coarse square to the next, and
    // never quite none.
    std::vector<float> fine(grid.count());
    for_squares(grid, [&](Index square) {
        const float east = ((static_cast<float>(grid.column(square)) + 0.5F) / each) - 0.5F;
        const float south = ((static_cast<float>(grid.row(square)) + 0.5F) / each) - 0.5F;
        const auto column = static_cast<std::int32_t>(std::floor(east));
        const auto row = static_cast<std::int32_t>(std::floor(south));
        const float along = east - static_cast<float>(column);
        const float north = std::lerp(rain.at(column, row), rain.at(column + 1, row), along);
        const float below =
            std::lerp(rain.at(column, row + 1), rain.at(column + 1, row + 1), along);
        fine[square] = std::max(std::lerp(north, below, south - static_cast<float>(row)), 0.1F);
    });
    return fine;
}

} // namespace mapgen
