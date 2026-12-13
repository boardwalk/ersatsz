#pragma once

#include "mapgen/flow.h"
#include "mapgen/grid.h"

#include <cstdint>
#include <span>

namespace mapgen {

// What happens last, and so lately that the rivers have had no time to mend
// it: ice comes and goes, and the sea rises.
//
// The world as we know it is one just out of an ice age, and a good deal of
// what makes land look like land is from that: most lakes, the long inlets
// of cold coasts, coasts everywhere that are the valleys and hills of dry
// land with the sea let in among them.
struct IceSettings {
    std::uint64_t seed = 1;
    // How warm it is at the level of the sea along the middle of the world,
    // and how much colder along its north and south edge, in degrees.
    float warmest = 27.0F;
    float colder = 50.0F;
    // How much colder it is for each metre up.
    float lapse = 0.0065F;
    // Where it is colder than this the ice lay, in the cold of the ice age.
    float freezing = 2.0F;
    // Where it is colder than this, snow lies all year now; and the snow
    // line is never lower than `lowest_snow` metres, however cold, since
    // the ice of the coldest places is frozen to the ground and wears it
    // little.
    float snow = -3.0F;
    float lowest_snow = 1500.0F;
    // How deep the ice dug along the biggest valleys, in metres. It digs
    // whether or not there is a way out for water below, which rivers
    // cannot, and that is what leaves lakes behind, and inlets where the
    // sea gets in.
    float dig = 300.0F;
    // How deep it scoured the ground between, in metres.
    float scour = 45.0F;
    // How far the ground still sags where the ice was thickest, in metres.
    float sag = 60.0F;
    // How much of the world is left as land when the sea has risen, as a
    // part of the whole, and the least and most the sea may rise to leave
    // it, in metres.
    float land = 0.29F;
    float least_rise = 10.0F;
    float most_rise = 35.0F;
    // How many squares' width of drowned valley the rivers have filled in
    // again since the sea rose, where there was no ice. Where the ice was,
    // the rock is bare and the rivers bring little, and the inlets stay.
    std::int32_t silted = 3;
};

// How cold a place is: nothing where the ice never came, one where it lay
// thick. `ground` is how high the place is, in metres.
[[nodiscard]] float ice_cover(const Grid& grid, const IceSettings& settings, Index square,
                              float ground);

// How high the snow line is over a square now, in metres above the sea.
[[nodiscard]] float snow_line(const Grid& grid, const IceSettings& settings, Index square);

// Lets the ice dig. `flow` is where the water went before the ice came: the
// ice followed the valleys too.
void glaciate(const Grid& grid, const Flow& flow, const IceSettings& settings,
              std::span<float> ground);

// Raises the sea, by lowering everything else. Gives how far it rose, in
// metres.
float raise_sea(const IceSettings& settings, std::span<float> ground);

// Fills in the narrow arms of the sea that rivers would have silted up since
// it rose: sea with land on most sides of it, where the ice never came.
void silt_inlets(const Grid& grid, const IceSettings& settings, std::span<float> ground);

} // namespace mapgen
