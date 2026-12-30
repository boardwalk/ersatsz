#pragma once

#include "land/map.h"
#include "land/map_land.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

// Maps that checks make in code, so that they are the same on every machine.
namespace check {

// The checks have their land here, and new players of the small game start here.
inline constexpr world::Cell kLandStart(-32'694'200, 0, -14'393'400);

// A valid map: one column of squares is sea, and the water of all others runs
// west to it. A river of three nodes runs along row 8.
constexpr std::int32_t kSeaColumn = 12;
constexpr std::uint8_t kWest = 4;
// `first` is the column where the river starts, and `across` the size of the
// grid.
inline land::Map make_sound_map(std::int32_t first, std::int32_t across = 16) {
    land::Map map;
    map.seed = 7;
    map.size = across;
    for (std::int32_t row = 0; row < map.size; ++row) {
        for (std::int32_t column = 0; column < map.size; ++column) {
            const std::int32_t upstream = (column - kSeaColumn + map.size) % map.size;
            const bool sea = upstream == 0;
            map.heights.push_back(static_cast<std::int16_t>(sea ? -100 : 10 + (20 * upstream)));
            map.down.push_back(sea ? land::Map::kNoDirection : kWest);
            map.relief.push_back(0);
            map.shaped.push_back(sea ? land::Map::ShapedBy::Sediment : land::Map::ShapedBy::Water);
            // No rock beds, and enough rain for soil.
            map.raised.push_back(0);
            map.cover.push_back(0);
            map.sediment.push_back(0);
            map.rain.push_back(50);
        }
    }
    for (std::int32_t node = 0; node < 3; ++node) {
        const land::MapPlace place = land::get_water_place(map.seed, map.size, first - node, 8);
        map.rivers.push_back({
            .x = place.x,
            .z = place.z,
            .height = 300 - (100 * node),
            .flow = static_cast<std::uint32_t>(10 * (node + 1)),
            .down = node < 2 ? static_cast<std::uint32_t>(node + 1) : land::Map::kNone,
            .lake = land::Map::kNone,
        });
    }
    return map;
}

inline world::Cell get_water_cell(const land::Map& map, std::int32_t column, std::int32_t row) {
    const land::MapPlace place = land::get_water_place(map.seed, map.size, column, row);
    return {place.x, 0, place.z};
}

// With beds, the old rock reaches 3000 m above the water, over all of the
// ground, so there are beds everywhere.
inline land::Map make_steep_map(bool beds) {
    land::Map steep = make_sound_map(8, 1024);
    for (std::size_t square = 0; square < steep.heights.size(); ++square) {
        if (steep.heights[square] > 0) {
            steep.relief[square] = 255;
            steep.shaped[square] = static_cast<land::Map::ShapedBy>(
                (square / static_cast<std::size_t>(steep.size)) % 3);
            if (beds) {
                steep.raised[square] = static_cast<std::int16_t>(steep.heights[square] + 3000);
                steep.cover[square] = 255;
            }
        }
    }
    return steep;
}

// Searches along a line up a hillside.
inline world::Cell find_highest_wall(const land::MapLand& land) {
    const world::Cell corner = get_water_cell(land.get_map(), 20, 30);
    const std::int32_t square = land::get_square_size(land.get_map());
    std::int32_t highest = 0;
    world::Cell wall = corner;
    for (std::int32_t step = 0; step < 6000; ++step) {
        const world::Cell at(corner.x + (square / 2) - 3000 + step, 0,
                             corner.z + (square / 3) + (step / 3));
        const std::int32_t rise =
            std::abs(land.get_height(at.x + 1, at.z, 1) - land.get_height(at.x, at.z, 1));
        if (rise > highest) {
            highest = rise;
            wall = at;
        }
    }
    return wall;
}

} // namespace check
