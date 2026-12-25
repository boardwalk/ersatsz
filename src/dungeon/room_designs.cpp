#include "dungeon/room_designs.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace dungeon {

namespace {

constexpr std::int32_t kMiddle = kColumnCells / 2;

world::Box make_box(world::Cell low, world::Cell high) {
    return {.low = low, .size = high - low};
}

RoomDesign make_box_room(std::string_view name, std::int32_t half_width, std::int32_t height,
                         std::span<const world::Side> doors, bool takes_drop) {
    RoomDesign design;
    design.name = name;
    design.size = {1, (height + kFloorCells - 1) / kFloorCells, 1};
    design.air = {
        make_box({kMiddle - half_width, 0, kMiddle - half_width},
                 {kMiddle + half_width, height, kMiddle + half_width}),
    };
    design.hub = {kMiddle, 0, kMiddle};
    for (const world::Side side : doors) {
        const world::Cell direction = get_direction(side);
        const world::Cell sill =
            design.hub + world::Cell(direction.x * half_width, 0, direction.z * half_width);
        design.doorways.push_back({.sill = sill, .side = side, .takes_drop = takes_drop});
        design.paths.push_back(
            {sill - world::Cell(direction.x * 2, 0, direction.z * 2), design.hub});
    }
    const std::int32_t key_offset = half_width - 3;
    design.keys = {
        design.hub + world::Cell(key_offset, 0, key_offset),
        design.hub + world::Cell(-key_offset, 0, key_offset),
        design.hub + world::Cell(-key_offset, 0, -key_offset),
    };
    design.spawners = {design.hub + world::Cell(-4, 0, 4), design.hub + world::Cell(4, 0, -4)};
    return design;
}

constexpr std::array kEverySide = {
    world::Side::East,
    world::Side::South,
    world::Side::West,
    world::Side::North,
};

RoomDesign make_plain_room() {
    RoomDesign design = make_box_room("plain", 9, 10, kEverySide, false);
    design.can_be_start = true;
    return design;
}

RoomDesign make_closet() {
    RoomDesign design = make_box_room("closet", 6, 10, kEverySide, false);
    design.spawners = {design.hub};
    design.can_be_start = true;
    return design;
}

// Passages can drop into this one on any side.
RoomDesign make_hall() {
    RoomDesign design = make_box_room("hall", 10, 19, kEverySide, true);
    design.can_be_start = true;
    for (const std::int32_t x : {12, 26}) {
        for (const std::int32_t z : {12, 26}) {
            design.parts.push_back({.box = make_box({x, 0, z}, {x + 2, 19, z + 2})});
        }
    }
    design.keys = {{23, 0, 23}, {17, 0, 23}, {17, 0, 17}};
    design.spawners = {{16, 0, 20}, {24, 0, 20}, {20, 0, 25}};
    return design;
}

RoomDesign make_dais() {
    constexpr std::array doors = {world::Side::South, world::Side::West, world::Side::North};
    RoomDesign design = make_box_room("dais", 9, 10, doors, false);
    design.keys.clear();
    design.gold_path = {{26, 0, 20}};
    return design;
}

// A pit with stepping stones across it. Players who fall in can walk out up
// the ramps.
RoomDesign make_pit() {
    RoomDesign design;
    design.name = "pit";
    design.size = {2, 3, 1};
    design.air = {
        make_box({11, 8, 10}, {26, 20, 30}),
        make_box({26, 0, 10}, {54, 20, 30}),
        make_box({54, 8, 10}, {69, 20, 30}),
    };
    design.parts = {
        {.box = make_box({30, 0, 18}, {34, 8, 22})},
        {.box = make_box({38, 0, 18}, {42, 10, 22})},
        {.box = make_box({46, 0, 18}, {50, 8, 22})},
        {
            .shape = world::Shape::Ramp,
            .box = make_box({26, 0, 10}, {42, 8, 14}),
            .high_side = world::Side::West,
        },
        {
            .shape = world::Shape::Ramp,
            .box = make_box({38, 0, 26}, {54, 8, 30}),
            .high_side = world::Side::East,
        },
    };
    design.doorways = {
        {.sill = {69, 8, 20}, .side = world::Side::East},
        {.sill = {60, 8, 30}, .side = world::Side::South},
        {.sill = {11, 8, 20}, .side = world::Side::West},
        {.sill = {20, 8, 10}, .side = world::Side::North},
    };
    design.hub = {61, 8, 20};
    const std::vector<world::Cell> stones = {
        {24, 8, 20}, {32, 8, 20}, {40, 10, 20}, {48, 8, 20}, {56, 8, 20}, {61, 8, 20},
    };
    design.paths = {
        {{67, 8, 20}, {61, 8, 20}},
        {{60, 8, 28}, {61, 8, 20}},
        {{13, 8, 20}},
        {{20, 8, 12}, {20, 8, 20}},
    };
    for (const std::size_t west_doorway : {std::size_t{2}, std::size_t{3}}) {
        design.paths.at(west_doorway)
            .insert(design.paths.at(west_doorway).end(), stones.begin(), stones.end());
    }
    design.keys = {{65, 8, 26}, {65, 8, 14}, {57, 8, 14}};
    design.spawners = {{61, 8, 17}, {18, 8, 24}};
    return design;
}

// Three pillars, each higher than the last, with the goal on top.
RoomDesign make_pillars() {
    RoomDesign design;
    design.name = "pillars";
    design.size = {1, 2, 1};
    design.air = {make_box({9, 0, 9}, {31, 14, 31})};
    design.parts = {
        {.box = make_box({24, 0, 25}, {28, 2, 29})},
        {.box = make_box({24, 0, 18}, {28, 4, 22})},
        {.box = make_box({24, 0, 11}, {28, 5, 15})},
    };
    design.doorways = {
        {.sill = {20, 0, 31}, .side = world::Side::South},
        {.sill = {9, 0, 20}, .side = world::Side::West},
        {.sill = {20, 0, 9}, .side = world::Side::North},
    };
    design.hub = {16, 0, 20};
    design.paths = {
        {{20, 0, 29}, {16, 0, 20}},
        {{11, 0, 20}, {16, 0, 20}},
        {{20, 0, 11}, {16, 0, 20}},
    };
    design.gold_path = {{20, 0, 27}, {26, 2, 27}, {26, 4, 20}, {26, 5, 13}};
    design.spawners = {{14, 0, 16}, {14, 0, 25}};
    return design;
}

// Two steps that must be jumped, up to a doorway on the next floor.
RoomDesign make_steps() {
    RoomDesign design;
    design.name = "steps";
    design.size = {1, 3, 1};
    design.air = {make_box({11, 0, 12}, {29, 20, 28})};
    design.parts = {
        {.box = make_box({17, 0, 12}, {21, 4, 28})},
        {.box = make_box({21, 0, 12}, {29, 8, 28})},
    };
    design.doorways = {
        {.sill = {29, 8, 20}, .side = world::Side::East},
        {.sill = {11, 0, 20}, .side = world::Side::West},
    };
    design.hub = {14, 0, 20};
    design.paths = {
        {{27, 8, 20}, {19, 4, 20}, {14, 0, 20}},
        {{13, 0, 20}, {14, 0, 20}},
    };
    design.keys = {{14, 0, 25}, {14, 0, 15}, {13, 0, 23}};
    design.spawners = {design.hub};
    return design;
}

// `depth` is the size of the block from north to south, before the rotation.
world::Cell rotate_quarter(world::Cell point, std::int32_t depth) {
    return {depth - point.z, point.y, point.x};
}

RoomDesign rotate_quarter(const RoomDesign& design) {
    const std::int32_t depth = design.size.z * kColumnCells;
    RoomDesign result = design;
    result.size = {design.size.z, design.size.y, design.size.x};
    const auto rotate_box = [depth](const world::Box& box) {
        const world::Cell low = rotate_quarter(box.low + world::Cell(0, 0, box.size.z), depth);
        return world::Box{.low = low, .size = {box.size.z, box.size.y, box.size.x}};
    };
    const auto rotate_side = [](world::Side side) {
        return static_cast<world::Side>((static_cast<std::uint8_t>(side) + 1U) % 4U);
    };
    for (world::Box& air : result.air) {
        air = rotate_box(air);
    }
    for (RoomPart& part : result.parts) {
        part.box = rotate_box(part.box);
        part.high_side = rotate_side(part.high_side);
    }
    for (Doorway& doorway : result.doorways) {
        doorway.sill = rotate_quarter(doorway.sill, depth);
        doorway.side = rotate_side(doorway.side);
    }
    result.hub = rotate_quarter(design.hub, depth);
    for (std::vector<world::Cell>& path : result.paths) {
        for (world::Cell& cell : path) {
            cell = rotate_quarter(cell, depth);
        }
    }
    for (world::Cell& key : result.keys) {
        key = rotate_quarter(key, depth);
    }
    for (world::Cell& spawner : result.spawners) {
        spawner = rotate_quarter(spawner, depth);
    }
    for (world::Cell& cell : result.gold_path) {
        cell = rotate_quarter(cell, depth);
    }
    return result;
}

} // namespace

const std::vector<RoomDesign>& get_room_designs() {
    static const std::vector<RoomDesign> designs = {
        make_plain_room(), make_closet(),  make_hall(),  make_dais(),
        make_pit(),        make_pillars(), make_steps(),
    };
    return designs;
}

RoomDesign rotate_design(const RoomDesign& design, std::uint32_t quarters) {
    RoomDesign result = design;
    for (std::uint32_t quarter = 0; quarter < quarters % 4U; ++quarter) {
        result = rotate_quarter(result);
    }
    return result;
}

} // namespace dungeon
