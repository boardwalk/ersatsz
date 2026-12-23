#pragma once

#include "flow.h"
#include "grid.h"

#include <cstdint>
#include <span>

namespace mapgen {

// Ice carves the land, and then the sea rises. kUsage in main.cpp explains the
// settings that are options.
struct IceSettings {
    std::uint64_t seed = 1;
    // Degrees at sea level in the middle of the world, how much colder it is at
    // the edges, and how much colder for each metre up.
    float warmest = 27.0F;
    float colder = 50.0F;
    float lapse = 0.0065F;
    // Ice lay where it is colder than the first, and snow lies all year where
    // it is colder than the second, but only above `lowest_snow` metres.
    float freezing = 2.0F;
    float snow = -3.0F;
    float lowest_snow = 1500.0F;
    float dig = 300.0F;
    float scour = 45.0F;
    float sag = 60.0F;
    // The limits are for the rise of the sea, in metres.
    float land = 0.29F;
    float least_rise = 10.0F;
    float most_rise = 35.0F;
    // Squares of drowned valley that rivers have filled again, where there was
    // no ice.
    std::int32_t silted = 3;
};

// From 0 for no ice to 1 for thick ice. `ground` is in metres.
[[nodiscard]] float get_ice_cover(const Grid& grid, const IceSettings& settings, Index square,
                                  float ground);

// In metres above the sea.
[[nodiscard]] float get_snow_line(const Grid& grid, const IceSettings& settings, Index square);

// `flow` is from before the ice, which follows the valleys.
void apply_ice(const Grid& grid, const Flow& flow, const IceSettings& settings,
               std::span<float> ground);

// Lowers the ground, and returns the distance in metres.
float raise_sea(const IceSettings& settings, std::span<float> ground);

// Turns sea with land on most sides into land, except where ice was.
void fill_inlets(const Grid& grid, const IceSettings& settings, std::span<float> ground);

} // namespace mapgen
