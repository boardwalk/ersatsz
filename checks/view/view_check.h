#pragma once

#include "render/renderer.h"

#include <cstdint>

namespace viewcheck {

// Checks how dungeons are shown against the rule in client/dungeon_view.h.
//
// For the first dungeon and for each of the awkward ones, it draws `cases`
// pictures from cameras put anywhere at all, looking into one place after
// another, with every surface coloured by where it is. For each picture it
// works out what the rule says should be at each of a spread of pixels, by
// following the line of sight through the pieces and the spaces themselves,
// with no meshes, no doorways and no graphics card, and compares the two.
// Pixels on the edge of something are left out, since which side of an edge
// a pixel falls on is not what is being checked.
//
// Says what it found, saves the pictures that were wrong in the system's
// temporary folder, under `ersatsz-viewcheck`, and returns whether every
// picture was right.
bool check_views(render::Renderer& renderer, std::uint64_t cases);

} // namespace viewcheck
