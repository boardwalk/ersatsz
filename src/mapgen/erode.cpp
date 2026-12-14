#include "mapgen/erode.h"

#include "mapgen/rows.h"
#include "world/beds.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <vector>

namespace mapgen {

float rock_softness(std::uint64_t seed, float bed, float lying, float cover) {
    // What water laid down is loose.
    if (lying > 2.0F) {
        return 2.0F;
    }
    if (bed < -cover) {
        return 0.7F;
    }
    const auto height =
        static_cast<std::int64_t>(std::floor(double{bed} * double{world::kBedMetre}));
    return world::hard_at(world::kGreatBeds, seed, height) ? 0.4F : 1.25F;
}

void wear(const Grid& grid, const Flow& flow, const Land& land, const ErodeSettings& settings,
          std::span<float> ground, std::span<float> rock) {
    const std::size_t count = ground.size();
    const float cell = grid.square() * grid.square();
    std::vector<float> raised(count);
    for (std::size_t square = 0; square < count; ++square) {
        raised[square] = ground[square] + (land.uplift[square] * settings.years);
    }
    // What does not change from one going-over to the next: how far each
    // square is from the one below it, how hard its river cuts, and how
    // readily it drops what it carries.
    std::vector<float> run(count);
    std::vector<float> cut(count);
    std::vector<float> drop(count);
    for_squares(grid, [&](Index square) {
        const Index below = flow.to[square];
        if (below == square) {
            return;
        }
        run[square] = grid.apart(square, below);
        const float soft =
            land.soft[square] * rock_softness(land.seed, ground[square] - land.top[square],
                                              ground[square] - rock[square], land.cover[square]);
        cut[square] =
            settings.wear * soft * std::sqrt(flow.area[square]) * settings.years / run[square];
        // Never more readily than a stream with one square of land
        // behind it and a metre of rain, however dry the country.
        drop[square] = settings.settle * std::min(cell / flow.area[square], 1.0F);
    });
    // How high the water stands on each square once it has been worn: the
    // ground, or the lake or sea over it.
    std::vector<float> surface(count);
    // What the rivers bring to each square from upstream in the step, as a
    // depth over one square.
    std::vector<float> brought(count, 0.0F);

    // What a river lays down depends on what is cut upstream, and what is
    // cut upstream on how far the river below has cut. So the land is gone
    // over a few times: down the rivers to find what is carried, with the
    // heights of the time before, and up them to find the heights.
    for (std::int32_t pass = 0;; ++pass) {
        // Downstream first: each square is cut towards where the square
        // below it has already got to. That is what lets a step be many
        // thousands of years without the heights swinging, and what lets a
        // lake fall in the same step as the brim it spills over is cut down.
        for (const Index square : flow.order) {
            const Index below = flow.to[square];
            if (below == square) {
                // The sea floor only rises, and is land once it is out of
                // the sea.
                ground[square] = raised[square];
                surface[square] = std::max(raised[square], 0.0F);
                continue;
            }
            // A river cuts no deeper than the water it runs into.
            const float base = surface[below];
            if (raised[square] <= base) {
                // Under a lake nothing is cut, and everything brought stays.
                const float silted =
                    raised[square] + brought[square] + (settings.silt * settings.years);
                ground[square] = std::min(silted, base + (settings.grade * run[square]));
                surface[square] = std::max(ground[square], base);
                continue;
            }
            const float worn = ((raised[square] * (1.0F + drop[square])) + (cut[square] * base) +
                                (drop[square] * brought[square])) /
                               (1.0F + cut[square] + drop[square]);
            ground[square] = std::min(worn, base + (settings.steepest * run[square]));
            // Ice wears what stands above the snow line down towards it,
            // more where more snow falls, but no lower than the water the
            // square drains to.
            const float line = std::max(land.snow[square], base);
            if (ground[square] > line) {
                const float icy = settings.ice * settings.years *
                                  std::sqrt(std::clamp(land.rain[square], 0.3F, 2.0F));
                ground[square] = (ground[square] + (icy * line)) / (1.0F + icy);
            }
            surface[square] = ground[square];
        }
        if (pass >= settings.passes || settings.settle <= 0) {
            break;
        }
        // Upstream first: each square hands on what it was brought and what
        // was cut from it, less what was laid down on it.
        std::ranges::fill(brought, 0.0F);
        for (const Index square : flow.order | std::views::reverse) {
            const Index below = flow.to[square];
            if (below != square) {
                brought[below] += std::max(brought[square] + raised[square] - ground[square], 0.0F);
            }
        }
    }
    for (std::size_t square = 0; square < count; ++square) {
        rock[square] =
            std::min(rock[square] + (land.uplift[square] * settings.years), ground[square]);
    }
}

float land_scale(const ErodeSettings& settings, std::span<const float> ground) {
    std::vector<float> land;
    for (const float height : ground) {
        if (height > 0) {
            land.push_back(height);
        }
    }
    if (land.empty()) {
        return 1.0F;
    }
    // The height that a hundredth of the land is above.
    const auto top = land.size() - 1 - (land.size() / 100);
    std::nth_element(land.begin(), land.begin() + static_cast<std::ptrdiff_t>(top), land.end());
    return settings.high / land[top];
}

void scale_land(const ErodeSettings& settings, std::span<float> ground) {
    const float scale = land_scale(settings, ground);
    for (float& height : ground) {
        if (height > 0) {
            height *= scale;
        }
    }
}

void fill_puddles(const Grid& grid, const Flow& flow, const ErodeSettings& settings,
                  std::span<float> ground) {
    // Downstream first, so that each square filled in can be left a very
    // little higher than the one its water goes to. Filled dead level, the
    // water would have no way across that was better than any other, and
    // would cross in straight lines along the grid.
    for (const Index square : flow.order) {
        const bool shallow = flow.sea[square] == 0 && flow.level[square] > ground[square] &&
                             flow.level[square] - ground[square] < settings.puddle;
        if (shallow) {
            const Index below = flow.to[square];
            ground[square] = std::max(flow.level[square], ground[below]) +
                             (settings.grade * grid.apart(square, below));
        }
    }
}

} // namespace mapgen
