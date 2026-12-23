#pragma once

#include "flow.h"
#include "grid.h"

#include <cstdint>
#include <span>

namespace mapgen {

// kUsage in main.cpp explains the settings that are options.
struct ErodeSettings {
    std::int32_t steps = 150;
    float years = 2.0e5F;
    std::int32_t late = 30;
    // In metres a year, wear * sqrt(area in square metres) * slope.
    float wear = 1.0e-6F;
    float high = 4000.0F;
    float ice = 1.2e-7F;
    float steepest = 0.7F;
    float settle = 1.0F;
    std::int32_t passes = 2;
    float silt = 1.0e-5F;
    // The slope of filled ground, for water to flow across.
    float grade = 1.0e-5F;
    float puddle = 5.0F;
};

// Rates are in metres a year, and a softness of 1 is normal.
struct Land {
    std::span<const float> uplift;
    std::span<const float> soft;
    std::span<const float> rain;
    std::span<const float> snow;
    // The top of the rock without erosion, and the depth of the beds below it.
    std::span<const float> top;
    std::span<const float> cover;
    std::uint64_t seed = 1;
};

// Runs one step: uplift, rivers, sediment, lakes and ice. `flow` is from before
// the step, and `rock` is the height of the rock under the sediment.
void erode(const Grid& grid, const Flow& flow, const Land& land, const ErodeSettings& settings,
           std::span<float> ground, std::span<float> rock);

// `bed` is the height above the rock's top, and `lying` the depth of sediment.
[[nodiscard]] float get_rock_softness(std::uint64_t seed, float bed, float lying, float cover);

// With this, a hundredth of the land is above `settings.high`.
[[nodiscard]] float compute_height_scale(const ErodeSettings& settings,
                                         std::span<const float> ground);

// A finer grid makes higher land, since it follows rivers closer to their steep
// sources. Scaling afterwards lets a coarse grid preview a fine one.
void apply_height_scale(const ErodeSettings& settings, std::span<float> ground);

void fill_puddles(const Grid& grid, const Flow& flow, const ErodeSettings& settings,
                  std::span<float> ground);

} // namespace mapgen
