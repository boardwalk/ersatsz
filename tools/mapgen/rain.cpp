#include "rain.h"

#include "rows.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace mapgen {

namespace {

// The most squares each way that rain is computed on.
constexpr std::int32_t kCoarse = 512;

// Metres a year without the effect of land. `cold` goes from 0 in the middle of
// the world to 1 at the edges.
float get_latitude_rain(float cold) {
    const float middle = cold / 0.17F;
    const float temperate = (cold - 0.58F) / 0.16F;
    return 0.55F + (1.7F * std::exp(-middle * middle)) + (0.55F * std::exp(-temperate * temperate));
}

// The share of wind from the west. The rest is from the east.
float get_west_share(float cold) {
    const float t = std::clamp((cold - 0.3F) / 0.08F, 0.0F, 1.0F);
    const float back = std::clamp((cold - 0.72F) / 0.08F, 0.0F, 1.0F);
    return t - back;
}

// Follows the wind along one row. `step` is 1 for a wind from the west, and -1
// from the east.
void add_wind_rain(std::span<const float> heights, float square, std::int32_t step,
                   std::span<float> rain) {
    const auto across = static_cast<std::int32_t>(heights.size());
    // The metres over which air changes over the sea, over land, and in height.
    // It goes far over land, where most rain evaporates again.
    constexpr float kOverSea = 600'000.0F;
    constexpr float kOverLand = 7'000'000.0F;
    constexpr float kClimb = 2'200.0F;
    float wet = 0.5F;
    // Twice around, so that the start is as wet as the end.
    std::int32_t column = step > 0 ? 0 : across - 1;
    for (std::int32_t gone = 0; gone < across * 2; ++gone) {
        // Averages the climb over a few squares.
        constexpr std::int32_t kFetch = 4;
        const std::int32_t before = (column - (step * kFetch) + (across * kFetch)) % across;
        const float height = std::max(heights[static_cast<std::size_t>(column)], 0.0F);
        const float climbed =
            (height - std::max(heights[static_cast<std::size_t>(before)], 0.0F)) / kFetch;
        if (heights[static_cast<std::size_t>(column)] <= 0) {
            wet += (1.0F - wet) * (1.0F - std::exp(-square / kOverSea));
            rain[static_cast<std::size_t>(column)] = wet;
        } else {
            // Rising air rains hard, and sinking air hardly at all.
            const float pushed = std::clamp(1.0F + (350.0F * climbed / square), 0.4F, 3.0F);
            rain[static_cast<std::size_t>(column)] = wet * pushed;
            wet *= std::exp(-(square / kOverLand) - (std::max(climbed, 0.0F) / kClimb));
        }
        column = (column + step + across) % across;
    }
}

// Wraps around like the world.
struct CoarseGrid {
    std::int32_t across = 0;
    std::vector<float> values;

    explicit CoarseGrid(std::int32_t squares)
        : across(squares),
          values(static_cast<std::size_t>(squares) * static_cast<std::size_t>(squares)) {}

    [[nodiscard]] std::size_t get_index(std::int32_t column, std::int32_t row) const {
        return (static_cast<std::size_t>((row + across) % across) *
                static_cast<std::size_t>(across)) +
               static_cast<std::size_t>((column + across) % across);
    }
    [[nodiscard]] float get_value(std::int32_t column, std::int32_t row) const {
        return values[get_index(column, row)];
    }
};

CoarseGrid compute_mean_heights(const Grid& grid, std::span<const float> ground,
                                std::int32_t across) {
    CoarseGrid heights(across);
    const std::int32_t each = grid.get_size() / across;
    run_for_rows(across, [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t row = first; row < last; ++row) {
            for (std::int32_t column = 0; column < across; ++column) {
                float sum = 0;
                for (std::int32_t cell = 0; cell < each * each; ++cell) {
                    sum += ground[grid.get_square((column * each) + (cell % each),
                                                  (row * each) + (cell / each))];
                }
                heights.values[heights.get_index(column, row)] =
                    sum / static_cast<float>(each * each);
            }
        }
    });
    return heights;
}

CoarseGrid compute_wind_rain(const CoarseGrid& heights, float square) {
    CoarseGrid rain(heights.across);
    const auto across = static_cast<std::size_t>(heights.across);
    run_for_rows(heights.across, [&](std::int32_t first, std::int32_t last) {
        std::vector<float> west(across);
        std::vector<float> east(across);
        for (std::int32_t row = first; row < last; ++row) {
            const std::size_t start = heights.get_index(0, row);
            const std::span<const float> line(&heights.values[start], across);
            add_wind_rain(line, square, 1, west);
            add_wind_rain(line, square, -1, east);
            const float cold =
                std::abs(((static_cast<float>(row) + 0.5F) / static_cast<float>(heights.across)) -
                         0.5F) *
                2.0F;
            const float share = get_west_share(cold);
            for (std::size_t column = 0; column < across; ++column) {
                rain.values[start + column] =
                    get_latitude_rain(cold) *
                    ((share * west[column]) + ((1.0F - share) * east[column]));
            }
        }
    });
    return rain;
}

// Winds wander, mostly north and south.
CoarseGrid blur(const CoarseGrid& rain) {
    CoarseGrid wide(rain.across);
    constexpr std::int32_t kNorth = 4;
    constexpr std::int32_t kAlong = 2;
    run_for_rows(rain.across, [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t row = first; row < last; ++row) {
            for (std::int32_t column = 0; column < rain.across; ++column) {
                float sum = 0;
                float weight = 0;
                for (std::int32_t away = -kNorth; away <= kNorth; ++away) {
                    for (std::int32_t along = -kAlong; along <= kAlong; ++along) {
                        const auto share = static_cast<float>(kNorth + 1 - std::abs(away)) *
                                           static_cast<float>(kAlong + 1 - std::abs(along));
                        sum += share * rain.get_value(column + along, row + away);
                        weight += share;
                    }
                }
                wide.values[wide.get_index(column, row)] = sum / weight;
            }
        }
    });
    return wide;
}

} // namespace

std::vector<float> compute_rain(const Grid& grid, std::span<const float> ground) {
    const std::int32_t across = std::min(kCoarse, grid.get_size());
    const std::int32_t squares = grid.get_size() / across;
    const auto each = static_cast<float>(squares);
    const CoarseGrid rain = blur(compute_wind_rain(compute_mean_heights(grid, ground, across),
                                                   grid.get_square_size() * each));

    // Interpolated back to the grid, and never quite dry.
    std::vector<float> fine(grid.count());
    run_for_squares(grid, [&](Index square) {
        const float east = ((static_cast<float>(grid.get_column(square)) + 0.5F) / each) - 0.5F;
        const float south = ((static_cast<float>(grid.get_row(square)) + 0.5F) / each) - 0.5F;
        const auto column = static_cast<std::int32_t>(std::floor(east));
        const auto row = static_cast<std::int32_t>(std::floor(south));
        const float along = east - static_cast<float>(column);
        const float north =
            std::lerp(rain.get_value(column, row), rain.get_value(column + 1, row), along);
        const float below =
            std::lerp(rain.get_value(column, row + 1), rain.get_value(column + 1, row + 1), along);
        fine[square] = std::max(std::lerp(north, below, south - static_cast<float>(row)), 0.1F);
    });
    return fine;
}

} // namespace mapgen
