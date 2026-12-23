#include "erode.h"

#include "land/beds.h"
#include "rows.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <vector>

namespace mapgen {

float get_rock_softness(std::uint64_t seed, float bed, float lying, float cover) {
    if (lying > 2.0F) {
        return 2.0F;
    }
    if (bed < -cover) {
        return 0.7F;
    }
    const auto height =
        static_cast<std::int64_t>(std::floor(double{bed} * double{land::kBedMetre}));
    return land::is_hard_rock(land::kGreatBeds, seed, height) ? 0.4F : 1.25F;
}

void erode(const Grid& grid, const Flow& flow, const Land& land, const ErodeSettings& settings,
           std::span<float> ground, std::span<float> rock) {
    const std::size_t count = ground.size();
    const float cell = grid.get_square_size() * grid.get_square_size();
    std::vector<float> raised(count);
    for (std::size_t square = 0; square < count; ++square) {
        raised[square] = ground[square] + (land.uplift[square] * settings.years);
    }
    // The distance to the next square, and how easily the river cuts and drops
    // sediment. These stay the same in every pass.
    std::vector<float> run(count);
    std::vector<float> cut(count);
    std::vector<float> drop(count);
    run_for_squares(grid, [&](Index square) {
        const Index below = flow.to[square];
        if (below == square) {
            return;
        }
        run[square] = grid.measure_distance(square, below);
        const float soft = land.soft[square] *
                           get_rock_softness(land.seed, ground[square] - land.top[square],
                                             ground[square] - rock[square], land.cover[square]);
        cut[square] =
            settings.wear * soft * std::sqrt(flow.area[square]) * settings.years / run[square];
        // Limited to that of a stream from one square with a metre of rain.
        drop[square] = settings.settle * std::min(cell / flow.area[square], 1.0F);
    });
    // The height of the water, or of the ground if it is dry.
    std::vector<float> surface(count);
    // Sediment from upstream in this step, as a depth over the square.
    std::vector<float> brought(count, 0.0F);

    // Sediment depends on the cutting upstream, and cutting on the heights
    // downstream, so passes alternate between the two.
    for (std::int32_t pass = 0;; ++pass) {
        // Downstream first, towards the new height of the next square. This is
        // stable even with very long steps.
        for (const Index square : flow.order) {
            const Index below = flow.to[square];
            if (below == square) {
                // The sea floor only rises.
                ground[square] = raised[square];
                surface[square] = std::max(raised[square], 0.0F);
                continue;
            }
            const float base = surface[below];
            if (raised[square] <= base) {
                // Under a lake, all sediment stays.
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
            // Ice wears the ground down towards the snow line, and faster where
            // more snow falls.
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
        // Upstream first, to pass the sediment down.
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

float compute_height_scale(const ErodeSettings& settings, std::span<const float> ground) {
    std::vector<float> land;
    for (const float height : ground) {
        if (height > 0) {
            land.push_back(height);
        }
    }
    if (land.empty()) {
        return 1.0F;
    }
    const auto top = land.size() - 1 - (land.size() / 100);
    std::nth_element(land.begin(), land.begin() + static_cast<std::ptrdiff_t>(top), land.end());
    return settings.high / land[top];
}

void apply_height_scale(const ErodeSettings& settings, std::span<float> ground) {
    const float scale = compute_height_scale(settings, ground);
    for (float& height : ground) {
        if (height > 0) {
            height *= scale;
        }
    }
}

void fill_puddles(const Grid& grid, const Flow& flow, const ErodeSettings& settings,
                  std::span<float> ground) {
    for (const Index square : flow.order) {
        const bool shallow = flow.sea[square] == 0 && flow.level[square] > ground[square] &&
                             flow.level[square] - ground[square] < settings.puddle;
        if (shallow) {
            const Index below = flow.to[square];
            ground[square] = std::max(flow.level[square], ground[below]) +
                             (settings.grade * grid.measure_distance(square, below));
        }
    }
}

} // namespace mapgen
