#pragma once

#include "mapgen/flow.h"
#include "mapgen/grid.h"

#include <cstdint>
#include <span>

namespace mapgen {

struct ErodeSettings {
    // How many steps the land is worn for, and how many years each is.
    std::int32_t steps = 150;
    float years = 2.0e5F;
    // How many of the last steps the late lift is spread over.
    std::int32_t late = 30;
    // How easily rivers cut the ground. A river lowers its bed by this, times
    // the square root of the land draining through it in square metres, times
    // its slope, in metres a year. With more, the land settles into its
    // shape sooner. How high it ends up is set by `highest`.
    float wear = 1.0e-6F;
    // How high the land is when the wearing is done, in metres above the
    // sea: a hundredth of it is higher than `high`, and none of it higher
    // than `highest`.
    float high = 4000.0F;
    float highest = 8000.0F;
    // The steepest the ground stands, as a rise over a run.
    float steepest = 0.7F;
    // How readily a river drops what it carries. Everything worn off the land
    // upstream is carried down, and a river lays it down again at this rate
    // against how much water it has: with nothing, rivers only cut; with one
    // or so, a river loaded from the mountains builds a plain where it slows.
    float settle = 1.0F;
    // How many times a step goes over the land to settle what the rivers
    // carry with what they cut.
    std::int32_t passes = 2;
    // How fast the floor of a lake rises from what settles out of still
    // water, besides what its rivers bring, in metres a year.
    float silt = 1.0e-5F;
    // The slope a lake's floor is left with when it has filled, as a rise
    // over a run: enough that water finds its way across the plain it has
    // become.
    float grade = 1.0e-5F;
    // Standing water shallower than this many metres is not a lake: when the
    // wearing is done it is filled in, and is flat ground with a river
    // across it.
    float puddle = 5.0F;
};

// Wears the land for one step: it rises or sinks by its uplift, each river
// cuts down towards the water it runs into, and what is cut is carried
// downstream and some of it laid down again on the way. Where the rise and
// the cutting balance, the land keeps its shape. Ground that ends the step
// lower than the water it drains to is the floor of a lake, and keeps all
// that its rivers bring. What reaches the sea is lost. `flow` is where the
// water goes on the ground as it is before the step.
// `soft` is how easily the rock of each square wears, against the usual.
void wear(const Grid& grid, const Flow& flow, std::span<const float> uplift,
          std::span<const float> soft, const ErodeSettings& settings, std::span<float> ground);

// Makes the land taller or lower all over, so that its highest hundredth is
// as high as the settings ask, and squeezes what is higher still in under
// the highest it may be. It goes by a hundredth of the land and not by the
// one highest place, which may be a freak: a peak in a desert that nothing
// wears down.
//
// Left to itself, the land comes out higher the finer the grid, because a
// finer grid follows each river further up towards its source, where it is
// steepest. But land that has settled into its shape under rivers that cut
// half as easily is the same land twice as high, with every river where it
// was. So the height can be chosen afterwards, and a coarse grid gives a
// fair look at what a fine one will make.
void scale_land(const ErodeSettings& settings, std::span<float> ground);

// Fills in the standing water that is too shallow to be a lake.
void fill_puddles(const Flow& flow, const ErodeSettings& settings, std::span<float> ground);

} // namespace mapgen
