#include "world/room_pieces.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace world {

namespace {

constexpr std::int32_t kMiddle = kColumnCells / 2;

Box box(Cell low, Cell high) {
    return {.low = low, .size = high - low};
}

// A room that is one box of air with a doorway in the middle of each of the
// walls asked for, a hub in the middle, and keys towards three corners.
// `reach` is how far the walls are from the middle of the column, and
// `high` how high the roof is.
RoomPiece box_room(std::string_view name, std::int32_t reach, std::int32_t high,
                   std::span<const Side> doors, bool takes_drop) {
    RoomPiece piece;
    piece.name = name;
    piece.size = {1, (high + kFloorCells - 1) / kFloorCells, 1};
    piece.air = {
        box({kMiddle - reach, 0, kMiddle - reach}, {kMiddle + reach, high, kMiddle + reach}),
    };
    piece.hub = {kMiddle, 0, kMiddle};
    for (const Side side : doors) {
        const Cell out = toward(side);
        const Cell sill = piece.hub + Cell(out.x * reach, 0, out.z * reach);
        piece.doorways.push_back({.sill = sill, .out = side, .takes_drop = takes_drop});
        piece.paths.push_back({sill - Cell(out.x * 2, 0, out.z * 2), piece.hub});
    }
    const std::int32_t aside = reach - 3;
    piece.keys = {
        piece.hub + Cell(aside, 0, aside),
        piece.hub + Cell(-aside, 0, aside),
        piece.hub + Cell(-aside, 0, -aside),
    };
    return piece;
}

constexpr std::array kEverySide = {Side::East, Side::South, Side::West, Side::North};

// A bare room, 9 m square.
RoomPiece plain() {
    RoomPiece piece = box_room("plain", 9, 10, kEverySide, false);
    piece.start = true;
    return piece;
}

// A small bare room, 6 m square.
RoomPiece closet() {
    RoomPiece piece = box_room("closet", 6, 10, kEverySide, false);
    piece.start = true;
    return piece;
}

// A high room, 10 m square, that passages can drop into from 4 m up any of
// its walls, with a post in each corner.
RoomPiece hall() {
    RoomPiece piece = box_room("hall", 10, 19, kEverySide, true);
    piece.start = true;
    for (const std::int32_t x : {12, 26}) {
        for (const std::int32_t z : {12, 26}) {
            piece.things.push_back({.box = box({x, 0, z}, {x + 2, 19, z + 2})});
        }
    }
    piece.keys = {{23, 0, 23}, {17, 0, 23}, {17, 0, 17}};
    return piece;
}

// A room that ends a dungeon with nothing in the way: the gold at its east
// end.
RoomPiece dais() {
    constexpr std::array doors = {Side::South, Side::West, Side::North};
    RoomPiece piece = box_room("dais", 9, 10, doors, false);
    piece.keys.clear();
    piece.gold = {{26, 0, 20}};
    return piece;
}

// The pit room of the first dungeon: a bank at each end of a pit 14 m long
// and 4 m deep, crossed on three stepping stones, the middle one a metre
// higher. Whoever falls in walks out up a ramp along either wall, so
// falling costs a walk and no more. Two columns long.
RoomPiece pit() {
    RoomPiece piece;
    piece.name = "pit";
    piece.size = {2, 3, 1};
    piece.air = {
        box({11, 8, 10}, {26, 20, 30}),
        box({26, 0, 10}, {54, 20, 30}),
        box({54, 8, 10}, {69, 20, 30}),
    };
    piece.things = {
        {.box = box({30, 0, 18}, {34, 8, 22})},
        {.box = box({38, 0, 18}, {42, 10, 22})},
        {.box = box({46, 0, 18}, {50, 8, 22})},
        {.shape = Shape::Ramp, .box = box({26, 0, 10}, {42, 8, 14}), .high = Side::West},
        {.shape = Shape::Ramp, .box = box({38, 0, 26}, {54, 8, 30}), .high = Side::East},
    };
    piece.doorways = {
        {.sill = {69, 8, 20}, .out = Side::East},
        {.sill = {60, 8, 30}, .out = Side::South},
        {.sill = {11, 8, 20}, .out = Side::West},
        {.sill = {20, 8, 10}, .out = Side::North},
    };
    piece.hub = {61, 8, 20};
    // Across the stones from the west bank to the east.
    const std::vector<Cell> across = {
        {24, 8, 20}, {32, 8, 20}, {40, 10, 20}, {48, 8, 20}, {56, 8, 20}, {61, 8, 20},
    };
    piece.paths = {
        {{67, 8, 20}, {61, 8, 20}},
        {{60, 8, 28}, {61, 8, 20}},
        {{13, 8, 20}},
        {{20, 8, 12}, {20, 8, 20}},
    };
    for (const std::size_t from_west : {std::size_t{2}, std::size_t{3}}) {
        piece.paths.at(from_west).insert(piece.paths.at(from_west).end(), across.begin(),
                                         across.end());
    }
    piece.keys = {{65, 8, 26}, {65, 8, 14}, {57, 8, 14}};
    return piece;
}

// The pillars of the first dungeon's lower room: three of them along the
// east wall, each higher than the last, with the gold on top of the third.
RoomPiece pillars() {
    RoomPiece piece;
    piece.name = "pillars";
    piece.size = {1, 2, 1};
    piece.air = {box({9, 0, 9}, {31, 14, 31})};
    piece.things = {
        {.box = box({24, 0, 25}, {28, 2, 29})},
        {.box = box({24, 0, 18}, {28, 4, 22})},
        {.box = box({24, 0, 11}, {28, 5, 15})},
    };
    piece.doorways = {
        {.sill = {20, 0, 31}, .out = Side::South},
        {.sill = {9, 0, 20}, .out = Side::West},
        {.sill = {20, 0, 9}, .out = Side::North},
    };
    piece.hub = {16, 0, 20};
    piece.paths = {
        {{20, 0, 29}, {16, 0, 20}},
        {{11, 0, 20}, {16, 0, 20}},
        {{20, 0, 11}, {16, 0, 20}},
    };
    piece.gold = {{20, 0, 27}, {26, 2, 27}, {26, 4, 20}, {26, 5, 13}};
    return piece;
}

// The big steps of the first dungeon: a room that is come into on one floor
// and left on the next one up, by two steps of 2 m each, which take a jump.
RoomPiece steps() {
    RoomPiece piece;
    piece.name = "steps";
    piece.size = {1, 3, 1};
    piece.air = {box({11, 0, 12}, {29, 20, 28})};
    piece.things = {
        {.box = box({17, 0, 12}, {21, 4, 28})},
        {.box = box({21, 0, 12}, {29, 8, 28})},
    };
    piece.doorways = {
        {.sill = {29, 8, 20}, .out = Side::East},
        {.sill = {11, 0, 20}, .out = Side::West},
    };
    piece.hub = {14, 0, 20};
    piece.paths = {
        {{27, 8, 20}, {19, 4, 20}, {14, 0, 20}},
        {{13, 0, 20}, {14, 0, 20}},
    };
    piece.keys = {{14, 0, 25}, {14, 0, 15}, {13, 0, 23}};
    return piece;
}

// A point of a piece's block, a quarter turn on: east to south. `south` is
// how far the block went southwards before the turn.
Cell quarter_on(Cell point, std::int32_t south) {
    return {south - point.z, point.y, point.x};
}

RoomPiece quarter_on(const RoomPiece& piece) {
    const std::int32_t south = piece.size.z * kColumnCells;
    RoomPiece turn = piece;
    turn.size = {piece.size.z, piece.size.y, piece.size.x};
    const auto turn_box = [south](const Box& old) {
        const Cell low = quarter_on(old.low + Cell(0, 0, old.size.z), south);
        return Box{.low = low, .size = {old.size.z, old.size.y, old.size.x}};
    };
    const auto turn_side = [](Side side) {
        return static_cast<Side>((static_cast<std::uint8_t>(side) + 1U) % 4U);
    };
    for (Box& air : turn.air) {
        air = turn_box(air);
    }
    for (RoomThing& thing : turn.things) {
        thing.box = turn_box(thing.box);
        thing.high = turn_side(thing.high);
    }
    for (Doorway& doorway : turn.doorways) {
        doorway.sill = quarter_on(doorway.sill, south);
        doorway.out = turn_side(doorway.out);
    }
    turn.hub = quarter_on(piece.hub, south);
    for (std::vector<Cell>& path : turn.paths) {
        for (Cell& place : path) {
            place = quarter_on(place, south);
        }
    }
    for (Cell& key : turn.keys) {
        key = quarter_on(key, south);
    }
    for (Cell& place : turn.gold) {
        place = quarter_on(place, south);
    }
    return turn;
}

} // namespace

const std::vector<RoomPiece>& room_pieces() {
    static const std::vector<RoomPiece> pieces = {
        plain(), closet(), hall(), dais(), pit(), pillars(), steps(),
    };
    return pieces;
}

RoomPiece turned(const RoomPiece& piece, std::uint32_t quarters) {
    RoomPiece turn = piece;
    for (std::uint32_t quarter = 0; quarter < quarters % 4U; ++quarter) {
        turn = quarter_on(turn);
    }
    return turn;
}

} // namespace world
