#include "ice.h"

#include "noise.h"
#include "rows.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace mapgen {

namespace {

struct Position {
    float u = 0;
    float v = 0;
};

Position get_position(const Grid& grid, Index square) {
    const auto across = static_cast<float>(grid.get_size());
    return {
        .u = (static_cast<float>(grid.get_column(square)) + 0.5F) / across,
        .v = (static_cast<float>(grid.get_row(square)) + 0.5F) / across,
    };
}

float smooth(float t) {
    t = std::clamp(t, 0.0F, 1.0F);
    return t * t * (3.0F - (2.0F * t));
}

// About 0 in the middle of the world to 1 at the edges.
float get_coldness(const IceSettings& settings, Position place) {
    const float straight = std::abs(place.v - 0.5F) * 2.0F;
    return straight + (0.06F * compute_layered_noise(place.u, place.v, 8, 3, settings.seed + 2000));
}

float compute_ice(const IceSettings& settings, Position place, float ground) {
    const float cold = std::max(get_coldness(settings, place), 0.0F);
    const float warmth = settings.warmest - (settings.colder * cold * cold) -
                         (settings.lapse * std::max(ground, 0.0F));
    return std::clamp((settings.freezing - warmth) / 4.0F, 0.0F, 1.0F);
}

} // namespace

float get_ice_cover(const Grid& grid, const IceSettings& settings, Index square, float ground) {
    return compute_ice(settings, get_position(grid, square), ground);
}

float get_snow_line(const Grid& grid, const IceSettings& settings, Index square) {
    const float cold = std::max(get_coldness(settings, get_position(grid, square)), 0.0F);
    const float at_sea = settings.warmest - (settings.colder * cold * cold);
    return std::max((at_sea - settings.snow) / settings.lapse, settings.lowest_snow);
}

void apply_ice(const Grid& grid, const Flow& flow, const IceSettings& settings,
               std::span<float> ground) {
    const std::size_t count = grid.count();
    // Ice digs more in valleys that drain more land, and in stretches with
    // sills between them.
    std::vector<float> dug(count, 0.0F);
    run_for_squares(grid, [&](Index square) {
        if (flow.sea[square] != 0) {
            return;
        }
        const Position place = get_position(grid, square);
        const float ice = compute_ice(settings, place, ground[square]);
        if (ice <= 0) {
            return;
        }
        // From 0 at a thousand square kilometres to 1 at three hundred
        // thousand.
        const float valley = smooth(std::log10(flow.area[square] / 1.0e9F) / 2.5F);
        const float stretch = std::clamp(
            (1.6F * compute_layered_noise(place.u, place.v, 256, 2, settings.seed + 2100)) - 0.1F,
            0.0F, 1.0F);
        dug[square] = ice * valley * stretch * settings.dig;
    });
    // Valleys carved by ice are ten kilometres wide or more.
    const auto widenings =
        std::clamp(static_cast<int>(std::lround(16'000.0F / grid.get_square_size())), 0, 3);
    for (int widening = 0; widening < widenings; ++widening) {
        const std::vector<float> narrow = dug;
        run_for_squares(grid, [&](Index square) {
            for (const Step step : kRound) {
                dug[square] =
                    std::max(dug[square], 0.55F * narrow[grid.get_neighbour(square, step)]);
            }
        });
    }

    run_for_squares(grid, [&](Index square) {
        const Position place = get_position(grid, square);
        const float ice = compute_ice(settings, place, ground[square]);
        // Leaves a broad hollow here and there.
        const float uneven = std::max(
            (1.6F * compute_layered_noise(place.u, place.v, 64, 3, settings.seed + 2200)) - 0.25F,
            0.0F);
        const float thick = smooth((get_coldness(settings, place) - 0.8F) / 0.15F) * settings.sag;
        if (flow.sea[square] == 0) {
            ground[square] -= dug[square] + (ice * uneven * settings.scour);
        }
        ground[square] -= thick;
    });
}

float raise_sea(const IceSettings& settings, std::span<float> ground) {
    std::vector<float> sorted(ground.begin(), ground.end());
    // Finds the height that the wanted share of the world is above.
    const auto shore = static_cast<std::size_t>(std::clamp(1.0F - settings.land, 0.0F, 1.0F) *
                                                static_cast<float>(sorted.size() - 1));
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(shore),
                     sorted.end());
    const float rise = std::clamp(sorted[shore], settings.least_rise, settings.most_rise);
    for (float& height : ground) {
        height -= rise;
    }
    return rise;
}

void fill_inlets(const Grid& grid, const IceSettings& settings, std::span<float> ground) {
    for (std::int32_t pass = 0; pass < settings.silted; ++pass) {
        const std::vector<float> before(ground.begin(), ground.end());
        run_for_squares(grid, [&](Index square) {
            if (before[square] > 0 || before[square] < -60.0F) {
                return;
            }
            int land = 0;
            for (const Step step : kRound) {
                land += before[grid.get_neighbour(square, step)] > 0 ? 1 : 0;
            }
            const bool bare = compute_ice(settings, get_position(grid, square), 0.0F) > 0;
            if (land >= 5 && !bare) {
                ground[square] = 1.0F;
            }
        });
    }
}

} // namespace mapgen
