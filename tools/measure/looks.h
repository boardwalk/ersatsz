#pragma once

#include "map.h"

#include <array>
#include <cstddef>
#include <vector>

// Compares how rooms look, by their shapes only.
namespace measure {

constexpr std::size_t kViewYaws = 16;
constexpr std::size_t kViewPitches = 5;

// The distances that can be seen from one spot, all around. As logarithms, because
// people notice proportions: a step of 1 is twice as far.
using View = std::array<float, kViewYaws * kViewPitches>;

// The views from all over a room or passage.
struct Look {
    std::vector<View> views;
    // Each view with its rows sorted, for a quick first comparison.
    std::vector<View> sorted;
    // The spot of each view.
    std::vector<SpotIndex> spots;
};

// Rooms that differ less than this look alike. Two with the same design differ by up
// to 0.15, because of their doorways, and two with different ones by more.
constexpr float kAlike = 0.15F;

// One for each room and passage, in the order of the level.
[[nodiscard]] std::vector<Look> gather_looks(const Map& map);

// Returns how much a room differs from the nearest thing to it in another one,
// however that is turned or mirrored. 1 means that distances differ by a factor of 2.
[[nodiscard]] float measure_difference(const Look& room, const Look& other);

// Remembers the looks that a player has seen.
class Memory {
public:
    // Returns the difference from the most similar look before it, or infinity for the
    // first one. Only keeps looks that are new, because the others add nothing.
    float add(const Look& look);
    // Returns the difference from the most similar view, or infinity without any.
    [[nodiscard]] float compare(const View& view) const;

private:
    std::vector<Look> seen_;
};

} // namespace measure
