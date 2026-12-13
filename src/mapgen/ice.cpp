#include "mapgen/ice.h"

#include "mapgen/noise.h"
#include "mapgen/rows.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace mapgen {

namespace {

struct Place {
    float u = 0;
    float v = 0;
};

Place place_of(const Grid& grid, Index square) {
    const auto across = static_cast<float>(grid.across());
    return {
        .u = (static_cast<float>(grid.column(square)) + 0.5F) / across,
        .v = (static_cast<float>(grid.row(square)) + 0.5F) / across,
    };
}

float smooth(float t) {
    t = std::clamp(t, 0.0F, 1.0F);
    return t * t * (3.0F - (2.0F * t));
}

// How far a place is from the warm middle of the world towards its cold
// edge: nothing to one. The line the cold follows is not straight.
float towards_cold(const IceSettings& settings, Place place) {
    const float straight = std::abs(place.v - 0.5F) * 2.0F;
    return straight + (0.06F * layered(place.u, place.v, 8, 3, settings.seed + 2000));
}

float ice_at(const IceSettings& settings, Place place, float ground) {
    const float cold = std::max(towards_cold(settings, place), 0.0F);
    const float warmth = settings.warmest - (settings.colder * cold * cold) -
                         (settings.lapse * std::max(ground, 0.0F));
    return std::clamp((settings.freezing - warmth) / 4.0F, 0.0F, 1.0F);
}

} // namespace

float ice_cover(const Grid& grid, const IceSettings& settings, Index square, float ground) {
    return ice_at(settings, place_of(grid, square), ground);
}

float snow_line(const Grid& grid, const IceSettings& settings, Index square) {
    const float cold = std::max(towards_cold(settings, place_of(grid, square)), 0.0F);
    const float at_sea = settings.warmest - (settings.colder * cold * cold);
    return std::max((at_sea - settings.snow) / settings.lapse, settings.lowest_snow);
}

void glaciate(const Grid& grid, const Flow& flow, const IceSettings& settings,
              std::span<float> ground) {
    const std::size_t count = grid.count();
    // How deep the ice digs each square along a valley. It digs more the
    // more ice comes down the valley, which is more the more land the
    // valley drains; and in stretches, with sills left between them.
    std::vector<float> dug(count, 0.0F);
    for_squares(grid, [&](Index square) {
        if (flow.sea[square] != 0) {
            return;
        }
        const Place place = place_of(grid, square);
        const float ice = ice_at(settings, place, ground[square]);
        if (ice <= 0) {
            return;
        }
        // Nothing for a valley that drains a thousand square
        // kilometres, all of it for one that drains three hundred
        // thousand.
        const float valley = smooth(std::log10(flow.area[square] / 1.0e9F) / 2.5F);
        const float stretch = std::clamp(
            (1.6F * layered(place.u, place.v, 256, 2, settings.seed + 2100)) - 0.1F, 0.0F, 1.0F);
        dug[square] = ice * valley * stretch * settings.dig;
    });
    // A valley the ice has been down is a good deal wider than a river's:
    // ten kilometres and more. On a fine grid that is several squares.
    const auto widenings =
        std::clamp(static_cast<int>(std::lround(16'000.0F / grid.square())), 0, 3);
    for (int widening = 0; widening < widenings; ++widening) {
        const std::vector<float> narrow = dug;
        for_squares(grid, [&](Index square) {
            for (const Step step : kRound) {
                dug[square] = std::max(dug[square], 0.55F * narrow[grid.beside(square, step)]);
            }
        });
    }

    for_squares(grid, [&](Index square) {
        const Place place = place_of(grid, square);
        const float ice = ice_at(settings, place, ground[square]);
        // Between the valleys the ice scours the ground unevenly,
        // and here and there leaves a broad hollow.
        const float uneven =
            std::max((1.6F * layered(place.u, place.v, 64, 3, settings.seed + 2200)) - 0.25F, 0.0F);
        // Where the ice was thickest the ground was pressed down
        // under it, and has not yet come all the way back up.
        const float thick = smooth((towards_cold(settings, place) - 0.8F) / 0.15F) * settings.sag;
        if (flow.sea[square] == 0) {
            ground[square] -= dug[square] + (ice * uneven * settings.scour);
        }
        ground[square] -= thick;
    });
}

float raise_sea(const IceSettings& settings, std::span<float> ground) {
    // The height that the asked-for share of the world is above.
    std::vector<float> sorted(ground.begin(), ground.end());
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

void silt_inlets(const Grid& grid, const IceSettings& settings, std::span<float> ground) {
    for (std::int32_t pass = 0; pass < settings.silted; ++pass) {
        const std::vector<float> before(ground.begin(), ground.end());
        for_squares(grid, [&](Index square) {
            if (before[square] > 0 || before[square] < -60.0F) {
                return;
            }
            int land = 0;
            for (const Step step : kRound) {
                land += before[grid.beside(square, step)] > 0 ? 1 : 0;
            }
            const bool bare = ice_at(settings, place_of(grid, square), 0.0F) > 0;
            if (land >= 5 && !bare) {
                ground[square] = 1.0F;
            }
        });
    }
}

} // namespace mapgen
