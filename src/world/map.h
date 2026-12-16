#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The map of the world: what the land is made from.
//
// The map does not say how high the ground is everywhere. It holds what
// cannot be worked out from nearby: how high the water of each square of a
// grid runs and which way it goes, how much the ground rises and falls
// inside the square and what gave it its shape, where the rivers run and
// how much water is in them, and where the lakes are. The ground itself is
// made from these where it is wanted: see world/map_land.h.
//
// A map is made by ersatsz-mapgen, which may work in any numbers it likes.
// What is kept here is whole numbers, so that everything made from a map
// comes out the same on every machine.
//
// The file is a list of named sections, so that more can be added.
namespace world {

struct Map {
    static constexpr std::uint32_t kNone = 0xffffffffU;

    // The ways water can go from a square: to one of the eight round it, as
    // squares east and squares south. East first, then round by the south.
    struct Way {
        std::int32_t east = 0;
        std::int32_t south = 0;
    };
    static constexpr std::array<Way, 8> kWays = {
        Way{.east = 1, .south = 0},  Way{.east = 1, .south = 1},  Way{.east = 0, .south = 1},
        Way{.east = -1, .south = 1}, Way{.east = -1, .south = 0}, Way{.east = -1, .south = -1},
        Way{.east = 0, .south = -1}, Way{.east = 1, .south = -1},
    };
    // What a square under the sea has for its way: its water goes nowhere.
    static constexpr std::uint8_t kNoWay = 8;

    // What gave the ground of a square its shape.
    enum class Shaped : std::uint8_t {
        // Running water, which cuts valleys with even sides.
        Water,
        // Ice, which leaves valleys with wide floors and steep walls.
        Ice,
        // What water laid down as it slowed: level ground, as on the floor
        // of a lake that has filled, beside a slow river, or under the sea.
        Laid,
    };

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
    // How high the bed of each square's water is where water_place puts it,
    // in metres above the sea, row by row from the north-west. More than
    // nothing is land; the rest is under the sea. On land this is the bottom
    // of the square's valley, and the ground round it stands higher.
    std::vector<std::int16_t> heights;
    // Which way the water of each square of land goes next: one of kWays, by
    // its number. From the bottom of a hollow that is uphill, towards the
    // way out. kNoWay for a square under the sea.
    std::vector<std::uint8_t> down;
    // How far the ground of each square rises above its water, between one
    // square's water and the next: the height of the ridges, in tens of
    // metres.
    std::vector<std::uint8_t> relief;
    // What gave each square's ground its shape.
    std::vector<Shaped> shaped;
    // The rock under each square: see world/beds.h. How high the top of the
    // old rock would stand there if none of it had been worn away, in metres
    // above the sea, which is what the beds in it are measured down from:
    // where the land has risen most it is highest, and the beds lie tilted
    // between. And how far down from that top the rock is in beds, in
    // fifties of metres: below that it is all one kind.
    std::vector<std::int16_t> raised;
    std::vector<std::uint8_t> cover;
    // How deep what water has laid down lies on the rock of each square, in
    // metres: 255 for that or more.
    std::vector<std::uint8_t> sediment;
    // How much rain falls on each square in a year, in fiftieths of a metre.
    std::vector<std::uint8_t> rain;
    // How many true metres a metre of the beds' own measure is, in parts of
    // 65,536.
    std::uint32_t bed_scale = 65536;
    std::vector<Node> rivers;
    std::vector<Lake> lakes;

    friend bool operator==(const Map&, const Map&) = default;
};

// How many cells a square of a map's grid is across.
[[nodiscard]] std::int32_t square_cells(const Map& map);

// A number that looks random, from one that does not: the same every time.
[[nodiscard]] constexpr std::uint64_t scrambled(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

// Somewhere in the world, in cells east and south of its middle.
struct MapPlace {
    std::int32_t x = 0;
    std::int32_t z = 0;

    friend constexpr bool operator==(const MapPlace&, const MapPlace&) = default;
};

// Where the water of a square is: the place its height is the height of, and
// where a river through it is put. It is up to 0.2 of a square off the
// square's middle each way, so that rivers do not come out as rows of dots
// on a grid, and is the same every time for the same seed. `column` and
// `row` may be off the edge of the grid: they wrap.
//
// It has to be less than a quarter of a square off. Two streams between
// neighbouring squares that have no square in common, and are not the two
// that run corner to corner across the same four, pass at least 0.7 of a
// square apart when drawn between middles; with places this near the middles
// they still cannot touch.
[[nodiscard]] MapPlace water_place(std::uint64_t seed, std::int32_t across, std::int32_t column,
                                   std::int32_t row);

// A map whose land is all level, `height` metres above the sea, with no
// sea, no ridges, no beds of rock, no rivers and no lakes: everywhere the
// same, so that what is put on the land is never in the way of the land.
// Its water all goes east, round the world and back, which is not sound but
// makes land all the same.
[[nodiscard]] Map flattened(Map map, std::int16_t height);

[[nodiscard]] bool save_map(const Map& map, const char* path);
// Nothing if the file cannot be read or is not a map.
[[nodiscard]] std::optional<Map> load_map(const char* path);

// What is wrong with a map, in words; nothing if it is sound. A sound map has
// something for every square in each of its grids, and beds of some size; the water of every
// square of land going to a square beside it and so on to the sea, never
// round in a ring and never across another's; every river on land, at the
// water of its square and going the way that goes, downhill and gathering
// water all the way; and heights that are as smooth across the edge of the
// grid as they are across the lines next to it.
[[nodiscard]] std::vector<std::string> map_faults(const Map& map);

} // namespace world
