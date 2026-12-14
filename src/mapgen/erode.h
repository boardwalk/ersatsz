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
    // shape sooner. How high it ends up is set by `high`.
    float wear = 1.0e-6F;
    // How high the land is when the wearing is done, in metres above the
    // sea: a hundredth of it is higher than this.
    float high = 4000.0F;
    // How hard ice wears ground that stands above the snow line: by this
    // part of its height above the line each year. This is what keeps a
    // mountain from rising for ever, and the less of it there is the higher
    // the highest peaks stand over the line.
    float ice = 1.2e-7F;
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

// What the land is made of and what happens to it, square by square.
struct Land {
    // How fast it rises, in metres a year. Less than nothing is sinking.
    std::span<const float> uplift;
    // How easily its rock wears, against the usual.
    std::span<const float> soft;
    // How much rain falls on it in a year, in metres.
    std::span<const float> rain;
    // How high the snow line is over it, in the same metres as the ground:
    // above this, snow lies all year and ice wears the ground down.
    std::span<const float> snow;
    // The rock under it: how high the top of the old rock would stand if
    // none had been worn away, which rises as the land does and is what the
    // beds are measured down from; and how far down from that top the rock
    // is in beds. See world/beds.h.
    std::span<const float> top;
    std::span<const float> cover;
    std::uint64_t seed = 1;
};

// Wears the land for one step: it rises or sinks by its uplift, each river
// cuts down towards the water it runs into, and what is cut is carried
// downstream and some of it laid down again on the way. Where the rise and
// the cutting balance, the land keeps its shape. Ground that ends the step
// lower than the water it drains to is the floor of a lake, and keeps all
// that its rivers bring. What reaches the sea is lost. Ground above the snow
// line is worn by ice as well, faster the higher it stands and the more
// snow falls on it. `flow` is where the water goes on the ground as it is
// before the step.
//
// `rock` is how high the surface of the rock is under each square: the
// ground itself, or lower by whatever water has laid down on it. A river on
// what was laid down cuts easily; on rock it cuts as the bed it has come
// down to is hard or soft. The rock rises with the land, and is cut down to
// wherever the ground is cut below it.
void wear(const Grid& grid, const Flow& flow, const Land& land, const ErodeSettings& settings,
          std::span<float> ground, std::span<float> rock);

// How easily a river cuts the ground of a square, against the usual, from
// what it has come down to: what was laid down, a hard or a soft bed, or
// the rock under the beds. `bed` is how high the ground is above the top of
// the old rock, `lying` how deep what was laid down lies on the rock, and
// `cover` how deep the beds go, all in metres.
[[nodiscard]] float rock_softness(std::uint64_t seed, float bed, float lying, float cover);

// How much taller or lower the land has to be made all over for its highest
// hundredth to be as high as the settings ask. It goes by a hundredth of the
// land and not by the one highest place, which may be a freak.
[[nodiscard]] float land_scale(const ErodeSettings& settings, std::span<const float> ground);

// Makes the land that much taller or lower.
//
// Left to itself, the land comes out higher the finer the grid, because a
// finer grid follows each river further up towards its source, where it is
// steepest. So the height is chosen afterwards, and a coarse grid gives a
// fair look at what a fine one will make.
void scale_land(const ErodeSettings& settings, std::span<float> ground);

// Fills in the standing water that is too shallow to be a lake, leaving
// the ground with a very slight fall the way the water went.
void fill_puddles(const Grid& grid, const Flow& flow, const ErodeSettings& settings,
                  std::span<float> ground);

} // namespace mapgen
