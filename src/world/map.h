#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The map of the world: what the land is made from.
//
// The map does not say how high the ground is everywhere. It holds what
// cannot be worked out from nearby: roughly how high the land stands, where
// the rivers run and how much water is in them, and where the lakes are. The
// ground itself is made from these where it is wanted.
//
// A map is made by ersatsz-mapgen, which may work in any numbers it likes.
// What is kept here is whole numbers, so that everything made from a map
// comes out the same on every machine.
//
// The file is a list of named sections, so that more can be added. What is
// in it now is a first try and will change when the game starts to read it.
namespace world {

struct Map {
    static constexpr std::uint32_t kNone = 0xffffffffU;

    // A place on a river. The water at a node goes on to another node, and so
    // on down to the sea.
    struct Node {
        // Where it is, in cells east and south of the middle of the world.
        std::int32_t x = 0;
        std::int32_t z = 0;
        // How high the water's surface is there, in steps above the sea.
        std::int32_t height = 0;
        // How much water it carries: the land that drains through it, in
        // square kilometres, each part of it counted for more or less as it
        // has more or less than a metre of rain a year.
        std::uint32_t flow = 0;
        // The node the water goes to next, or kNone where it reaches the sea.
        std::uint32_t down = kNone;
        // The lake it is under, or kNone.
        std::uint32_t lake = kNone;

        friend constexpr bool operator==(const Node&, const Node&) = default;
    };

    struct Lake {
        // Where one of its deep places is, in cells east and south of the
        // middle of the world.
        std::int32_t x = 0;
        std::int32_t z = 0;
        // How high its surface is, in steps above the sea.
        std::int32_t level = 0;
        // How many squares of the grid it covers.
        std::uint32_t squares = 0;

        friend constexpr bool operator==(const Lake&, const Lake&) = default;
    };

    // What the map was made from.
    std::uint64_t seed = 0;
    // How many squares the grid of heights has each way: a power of two. The
    // grid covers the whole world, so it meets itself at its edges.
    std::int32_t across = 0;
    // How high the ground is at about the middle of each square, in metres
    // above the sea, row by row from the north-west. More than nothing is
    // land; the rest is under the sea.
    std::vector<std::int16_t> heights;
    std::vector<Node> rivers;
    std::vector<Lake> lakes;

    friend bool operator==(const Map&, const Map&) = default;
};

// How many cells a square of a map's grid is across.
[[nodiscard]] std::int32_t square_cells(const Map& map);

[[nodiscard]] bool save_map(const Map& map, const char* path);
// Nothing if the file cannot be read or is not a map.
[[nodiscard]] std::optional<Map> load_map(const char* path);

// What is wrong with a map, in words; nothing if it is sound. A sound map has
// every river on land, running downhill and gathering water all the way to
// the sea, by steps no longer than a couple of squares, and its heights are
// as smooth across the edge of the grid as they
// are across the lines next to it.
[[nodiscard]] std::vector<std::string> map_faults(const Map& map);

} // namespace world
