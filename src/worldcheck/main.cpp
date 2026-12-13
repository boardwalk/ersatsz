// Checks the arithmetic of world coordinates, the pieces placed on the grid
// and the spaces between them: the parts with exact answers that everything
// else leans on.

#include "world/dungeon.h"
#include "world/land.h"
#include "world/map.h"
#include "world/pieces.h"
#include "world/position.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

namespace {

using world::Cell;
using world::Position;
using world::Sector;
using world::Vec3;

// What can be checked while compiling is.
static_assert(world::floor_divide(255, 256) == 0);
static_assert(world::floor_divide(256, 256) == 1);
static_assert(world::floor_divide(-1, 256) == -1);
static_assert(world::floor_divide(-256, 256) == -1);
static_assert(world::floor_divide(-257, 256) == -2);
static_assert(world::sector_of(Cell(0, 0, 0)) == Sector(0, 0, 0));
static_assert(world::sector_of(Cell(-1, 511, 512)) == Sector(-1, 0, 1));
static_assert(world::first_cell(Sector(-1, 0, 1)) == Cell(-512, 0, 512));
static_assert(world::chunk_of(Cell(-1, 31, 32)) == Cell(-32, 0, 32));
// A sector is a whole number of chunks, and a chunk a whole number of metres.
static_assert(world::kSectorCells % world::kChunkCells == 0);
static_assert(world::kChunkCells % world::kCellsPerMetre == 0);
// The home sector is the middle value on every axis: the top bit of each 21.
static_assert(world::id_of(Sector(0, 0, 0)).value ==
              ((1ULL << 20U) | (1ULL << 41U) | (1ULL << 62U)));
static_assert(world::id_of(Sector(-world::kSectorReach, -world::kSectorReach, -world::kSectorReach))
                  .value == 0);
static_assert(world::has_id(Sector(world::kSectorReach - 1, 0, -world::kSectorReach)));
static_assert(!world::has_id(Sector(world::kSectorReach, 0, 0)));
static_assert(world::wrapped(0) == 0 && world::wrapped(5) == 5 && world::wrapped(-5) == -5);
static_assert(world::wrapped(world::kWorldSectors / 2) == -world::kWorldSectors / 2);
static_assert(world::wrapped((world::kWorldSectors / 2) - 1) == (world::kWorldSectors / 2) - 1);
static_assert(world::wrapped(world::kWorldSectors + 7) == 7);
static_assert(world::wrapped(-world::kWorldSectors - 7) == -7);

int failures = 0;
int checks = 0;

void expect(bool good, const char* what,
            std::source_location where = std::source_location::current()) {
    checks += 1;
    if (!good) {
        failures += 1;
        std::fprintf(stderr, "%s:%u: wrong: %s\n", where.file_name(),
                     static_cast<unsigned>(where.line()), what);
    }
}

bool same(Vec3 a, Vec3 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

bool same(const Position& a, const Position& b) {
    return a.sector == b.sector && same(a.offset, b.offset);
}

void check_sector_ids() {
    const std::vector<Sector> sectors = {
        Sector(0, 0, 0),
        Sector(1, 2, 3),
        Sector(-1, -2, -3),
        Sector(world::kSectorReach - 1, -world::kSectorReach, 12345),
        Sector(-world::kSectorReach, world::kSectorReach - 1, -987654),
    };
    std::set<std::uint64_t> seen;
    for (const Sector sector : sectors) {
        const world::SectorId id = world::id_of(sector);
        expect(world::sector_of(id) == sector, "a sector comes back from its id");
        expect(id.value < (1ULL << 63U), "an id uses 63 bits");
        seen.insert(id.value);
    }
    expect(seen.size() == sectors.size(), "different sectors have different ids");
    expect(world::id_of(Sector(0, 0, 0)).value == 0x4000'0200'0010'0000ULL,
           "the home sector is the middle value on each axis");
}

void check_normalizing() {
    const auto size = static_cast<float>(world::kSectorSize);

    expect(same(world::normalized({.sector = {3, 4, 5}, .offset = {1.5F, 0.0F, 255.5F}}),
                {.sector = {3, 4, 5}, .offset = {1.5F, 0.0F, 255.5F}}),
           "a normalized position is left alone");
    expect(same(world::normalized({.sector = {0, 0, 0}, .offset = {size, 2.0F * size, 700.25F}}),
                {.sector = {1, 2, 2}, .offset = {0.0F, 0.0F, 188.25F}}),
           "offsets past the far side carry into the sector");
    expect(same(world::normalized({.sector = {0, 0, 0}, .offset = {-0.25F, -size, -300.0F}}),
                {.sector = {-1, -1, -2}, .offset = {255.75F, 0.0F, 212.0F}}),
           "offsets below zero borrow from the sector");

    // A hair below a sector's floor cannot be told from the floor once it is
    // measured from the sector underneath, so it lands on the floor.
    const Position hair =
        world::normalized({.sector = {7, 0, 0}, .offset = {-1.0e-9F, 0.0F, 0.0F}});
    expect(same(hair, {.sector = {7, 0, 0}, .offset = {0.0F, 0.0F, 0.0F}}),
           "a hair below a floor rounds on to the floor, in the same sector");

    // The largest float below 256 stays where it is.
    const float below = std::nextafter(size, 0.0F);
    expect(same(world::normalized({.sector = {0, 0, 0}, .offset = {below, below, below}}),
                {.sector = {0, 0, 0}, .offset = {below, below, below}}),
           "the last float in a sector stays in it");
}

void check_cells_and_distances() {
    // Cells are half a metre: this one is 996 m east, 3 m down and 412 m north.
    const Cell cell(1992, -6, -824);
    const Position corner = world::position_of(cell);
    expect(same(corner, {.sector = {3, -1, -2}, .offset = {228.0F, 253.0F, 100.0F}}),
           "a cell's corner, as sector and offset");
    expect(world::cell_of(corner) == cell, "a corner is in its own cell");
    expect(world::cell_of(world::position_of(cell, {0.999F, 0.5F, 0.0F})) == cell,
           "a point inside a cell is in that cell");
    expect(world::cell_of(world::position_of(cell, {1.0F, 1.0F, 1.0F})) == cell + Cell(1, 1, 1),
           "the far corner belongs to the next cell");
    expect(same(world::position_of(cell + Cell(1, 1, 1)).offset, {228.5F, 253.5F, 100.5F}),
           "the next cell is half a metre on");
    expect(same(world::to_metres(Cell(3, -4, 512)), {1.5F, -2.0F, 256.0F}), "cells as metres");

    // Across a sector line the distance is exact, because the sectors are
    // subtracted as whole numbers first.
    const Position west = {.sector = {3, 0, 0}, .offset = {255.5F, 10.0F, 20.0F}};
    const Position east = {.sector = {4, 0, 0}, .offset = {0.25F, 10.0F, 20.0F}};
    expect(same(world::from_to(west, east), {0.75F, 0.0F, 0.0F}), "a step across a sector line");
    expect(same(world::moved(west, {0.75F, 0.0F, 0.0F}), east), "moving across a sector line");
    expect(same(world::moved(east, {-0.75F, 0.0F, 0.0F}), west), "and back");

    // The same holds as far from home as there is as in the middle.
    const std::int32_t half = world::kWorldSectors / 2;
    const Sector far(half - 2, -world::kSectorReach, half - 1);
    const Position a = {.sector = far, .offset = {255.5F, 0.125F, 3.0F}};
    const Position b = world::moved(a, {1.0F, -0.25F, 0.5F});
    expect(same(b, {.sector = {far.x + 1, far.y - 1, far.z}, .offset = {0.5F, 255.875F, 3.5F}}),
           "moving across sector lines far from home");
    expect(same(world::from_to(a, b), {1.0F, -0.25F, 0.5F}), "and measuring it");

    // The world goes round, east to west and south to north, and not up and
    // down.
    const Position east_end = {.sector = {half - 1, 9, 0}, .offset = {255.5F, 1.0F, 2.0F}};
    const Position west_end = {.sector = {-half, 9, 0}, .offset = {0.25F, 1.0F, 2.0F}};
    expect(same(world::moved(east_end, {0.75F, 0.0F, 0.0F}), west_end),
           "a step east from the furthest east is the furthest west");
    expect(same(world::moved(west_end, {-0.75F, 0.0F, 0.0F}), east_end), "and back");
    expect(same(world::from_to(east_end, west_end), {0.75F, 0.0F, 0.0F}) &&
               same(world::from_to(west_end, east_end), {-0.75F, 0.0F, 0.0F}),
           "the way between them is the short way round");
    const Position south_end = {.sector = {0, 0, half - 1}, .offset = {0.0F, 0.0F, 255.0F}};
    expect(same(world::moved(south_end, {0.0F, 0.0F, 2.0F}),
                {.sector = {0, 0, -half}, .offset = {0.0F, 0.0F, 1.0F}}),
           "a step south from the furthest south is the furthest north");
    expect(same(world::normalized({.sector = {0, half, 0}, .offset = {}}),
                {.sector = {0, half, 0}, .offset = {}}),
           "up and down the world does not go round");
    // A cell counted the long way round is the same place.
    const Cell round(world::kWorldSectors * world::kSectorCells, 0, 0);
    expect(same(world::position_of(cell + round), corner) &&
               same(world::position_of(cell - round), corner),
           "a cell once more round the world is the same place");
    expect(same(world::from_to(world::position_of(Cell(-3, 0, 0) + round),
                               world::position_of(Cell(5, 0, 0))),
                {4.0F, 0.0F, 0.0F}),
           "and distances from it are the same");
}

void check_pieces() {
    const world::Piece box = {.low = {10, 0, -6}, .size = {4, 2, 3}};
    expect(world::corners(box).size() == 8, "a box has eight corners");
    expect(world::top_at(box, 0.0F, 0.0F) == 1.0F && world::top_at(box, 2.0F, 1.5F) == 1.0F,
           "a box is as high as its space all over");

    // A ramp 4 m long and 2 m high, highest on each side in turn.
    world::Piece ramp = {.shape = world::Shape::Ramp, .low = {0, 0, 0}, .size = {8, 4, 8}};
    expect(world::corners(ramp).size() == 6, "a ramp has six corners");
    expect(world::top_at(ramp, 0.0F, 1.0F) == 0.0F && world::top_at(ramp, 1.0F, 1.0F) == 0.5F &&
               world::top_at(ramp, 4.0F, 3.0F) == 2.0F,
           "a ramp that is highest on the east rises to the east");
    ramp.high = world::Side::West;
    expect(world::top_at(ramp, 0.0F, 1.0F) == 2.0F && world::top_at(ramp, 4.0F, 1.0F) == 0.0F,
           "and one highest on the west, to the west");
    ramp.high = world::Side::South;
    expect(world::top_at(ramp, 1.0F, 0.0F) == 0.0F && world::top_at(ramp, 1.0F, 3.0F) == 1.5F,
           "south");
    ramp.high = world::Side::North;
    expect(world::top_at(ramp, 1.0F, 0.0F) == 2.0F && world::top_at(ramp, 1.0F, 4.0F) == 0.0F,
           "north");
    expect(world::corners(ramp).size() == 6, "whichever way it faces");

    // Pieces that only touch do not overlap; pieces that share a cell do.
    const world::Piece beside = {.low = {14, 0, -6}, .size = {1, 1, 1}};
    const world::Piece inside = {.low = {13, 1, -4}, .size = {5, 5, 5}};
    expect(!world::overlap(box, beside) && !world::overlap(beside, box), "touching is not overlap");
    expect(world::overlap(box, inside) && world::overlap(inside, box), "sharing a cell is");

    const auto chunks = world::by_chunk({box, beside, inside, ramp});
    expect(chunks.size() == 2 && chunks.at(Cell(0, 0, -32)).size() == 3 &&
               chunks.at(Cell(0, 0, 0)).size() == 1,
           "pieces are grouped by the chunk their lowest corner is in");
}

// How many of a dungeon's pieces a point is inside.
std::ptrdiff_t solid_at(const world::Dungeon& dungeon, const world::Position& point) {
    return std::ranges::count_if(dungeon.pieces, [&point](const world::Piece& piece) {
        const world::Vec3 at = world::from_to(world::position_of(piece.low), point);
        const world::Vec3 size = world::to_metres(piece.size);
        return at.x > 0.0F && at.x < size.x && at.z > 0.0F && at.z < size.z && at.y > 0.0F &&
               at.y < world::top_at(piece, at.x, at.z);
    });
}

void check_ground() {
    // A block of ground 2 m square in a space 2 m high. Its corners are at
    // 0.5 m, 1 m, 1 m and 2 m: north-west, north-east, south-west, south-east.
    const world::Piece block = {
        .shape = world::Shape::Ground,
        .low = {0, 0, 0},
        .size = {4, 4, 4},
        .tops = {128, 256, 256, 512},
    };
    // Steps are whole parts of a metre that a float holds exactly, so these
    // heights are exact.
    const auto near = [](float height, float expected) { return height == expected; };
    expect(near(world::top_at(block, 0.0F, 0.0F), 0.5F) &&
               near(world::top_at(block, 2.0F, 0.0F), 1.0F) &&
               near(world::top_at(block, 0.0F, 2.0F), 1.0F) &&
               near(world::top_at(block, 2.0F, 2.0F), 2.0F),
           "ground is as high at each corner as it says");
    expect(near(world::top_at(block, 1.0F, 0.0F), 0.75F) &&
               near(world::top_at(block, 2.0F, 1.0F), 1.5F),
           "and runs straight along each edge between them");
    // The corners here make a ridge from north-west to south-east, so the
    // middle is half way between those two, above the other two.
    expect(near(world::top_at(block, 1.0F, 1.0F), 1.25F), "the middle is on the ridge");
    expect(world::corners(block).size() == 8, "its shape has a corner for each of its own");
    world::Piece wedge = block;
    wedge.tops = {0, 256, 0, 256};
    expect(world::corners(wedge).size() == 6, "less the ones that are down at the bottom");
}

// The made-up land: neighbouring places are close in height, it is the same
// again once round the world, and blocks agree where they meet.
void check_land() {
    const Cell centre(6000, 0, 2000);
    const std::int32_t round = world::kWorldSectors * world::kSectorCells;
    bool gentle = true;
    bool same_round = true;
    for (std::int32_t x = 5900; x < 6100; x += 7) {
        for (std::int32_t z = 1900; z < 2100; z += 11) {
            const std::int32_t here = world::land_height(centre, x, z, 1);
            gentle = gentle && std::abs(world::land_height(centre, x + 1, z, 1) - here) < 128 &&
                     std::abs(world::land_height(centre, x, z + 1, 1) - here) < 128;
            same_round = same_round && world::land_height(centre, x + round, z - round, 1) == here;
        }
    }
    expect(gentle, "the land has no step as high as a cell between neighbouring corners");
    expect(same_round, "the land is the same again once round the world");
    const world::Dungeon land = world::trial_land(centre, 32, 4, 1);
    std::map<std::array<std::int32_t, 2>, std::set<std::int32_t>> tops;
    for (const world::Piece& piece : land.pieces) {
        // West of the cave, where nothing is hollowed out of the ground.
        if (piece.shape != world::Shape::Ground || piece.low.x + piece.size.x > centre.x + 16) {
            continue;
        }
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::int32_t x = piece.low.x + (corner % 2 == 0 ? 0 : piece.size.x);
            const std::int32_t z = piece.low.z + (corner < 2 ? 0 : piece.size.z);
            tops[{x, z}].insert((piece.low.y * world::kStepsPerCell) + piece.tops.at(corner));
        }
    }
    const bool agree =
        std::ranges::all_of(tops, [](const auto& corner) { return corner.second.size() == 1; });
    expect(!tops.empty() && agree,
           "blocks of ground agree on the height of every corner they share");
}

// Whatever size of block the ground is made of, the cave is hollow, the mound
// over it is solid, and asking the land whether a point is in the ground
// gives the answer that the pieces give.
void check_land_ground() {
    const Cell centre(6000, 0, 2000);
    for (const std::int32_t size : {2, 4, 8}) {
        const world::Dungeon wide = world::trial_land(centre, 192, size, 13);
        const world::Land land = wide.land.value_or(world::Land{});
        const world::Box cave = wide.spaces.at(0).boxes.at(0);
        // The ground round the cave, made as it would be for standing on.
        world::Dungeon level;
        level.pieces = world::land_ground(land, cave.low.x - 16, cave.low.z - 16, cave.size.x + 32,
                                          cave.size.z + 32);
        const world::Vec3 extent = world::to_metres(cave.size);
        // Near its far end, and off the lines where blocks meet.
        const world::Position inside =
            world::moved(world::position_of(cave.low),
                         {extent.x - 3.3F, extent.y * 0.5F, (extent.z * 0.5F) + 0.3F});
        const world::Position over = world::moved(inside, {0.0F, extent.y, 0.0F});
        expect(solid_at(level, inside) == 0 && solid_at(level, over) == 1,
               "the cave is hollow under the mound, in blocks of any size");
        // At points all through the cave and the ground round it: every
        // metre and a half across, every half metre up.
        bool same_answer = true;
        for (std::int32_t i = 0; i < 24; ++i) {
            for (std::int32_t j = 0; j < 10; ++j) {
                for (std::int32_t k = 0; k < 32; ++k) {
                    const world::Position point = world::moved(
                        world::position_of(cave.low), {(static_cast<float>(i) * 1.5F) - 4.25F,
                                                       (static_cast<float>(k) * 0.5F) - 2.25F,
                                                       (static_cast<float>(j) * 1.5F) - 5.25F});
                    same_answer = same_answer && world::in_ground(land, centre, point) ==
                                                     (solid_at(level, point) > 0);
                }
            }
        }
        expect(same_answer, "the land and its pieces agree on what is in the ground");
    }

    // Far off, the ground is what is drawn there, in bigger blocks.
    const world::Dungeon wide = world::trial_land(centre, 192, 4, 13);
    const world::Land land = wide.land.value_or(world::Land{});
    const world::LandLevel far = world::land_level(land, 9, centre);
    const Cell corner(far.x + far.block, 0, far.z + (5 * far.block));
    const float top =
        static_cast<float>(world::land_height(centre, corner.x, corner.z, far.block)) /
        static_cast<float>(world::kStepsPerMetre);
    const world::Position at_top = world::moved(world::position_of(corner), {0.5F, top, 0.5F});
    expect(world::in_ground(land, centre, world::moved(at_top, {0.0F, -3.0F, 0.0F})) &&
               !world::in_ground(land, centre, world::moved(at_top, {0.0F, 3.0F, 0.0F})),
           "far off, the ground is as high as the big blocks drawn there are");
    // A big block on a mountainside, whose corners are hundreds of metres
    // apart in height: just under its highest corner is in the ground.
    const world::LandLevel steep = world::land_level(land, 10, centre);
    bool found = false;
    bool right = true;
    for (std::int32_t i = 0; i < steep.blocks && !found; ++i) {
        const Cell at(steep.x + (i * steep.block), 0, steep.z);
        const world::Column column = world::land_column(centre, at.x, at.z, steep.block);
        const std::array<std::int32_t, 4>& tops = column.layers.front().tops;
        const auto [lowest, highest] = std::ranges::minmax(tops);
        if (highest - lowest < 300 * world::kStepsPerMetre) {
            continue;
        }
        found = true;
        const auto high = static_cast<std::int32_t>(std::ranges::max_element(tops) - tops.begin());
        // Ten metres in from that corner, where the top is still within
        // twenty of it.
        const float across = static_cast<float>(steep.block) * world::kCellSize;
        const world::Position under =
            world::moved(world::position_of(at),
                         {high % 2 == 0 ? 10.0F : across - 10.0F,
                          static_cast<float>(highest) / static_cast<float>(world::kStepsPerMetre),
                          high < 2 ? 10.0F : across - 10.0F});
        right = world::in_ground(land, centre, world::moved(under, {0.0F, -30.0F, 0.0F})) &&
                !world::in_ground(land, centre, world::moved(under, {0.0F, 30.0F, 0.0F}));
    }
    expect(found && right, "a point under the high corner of a steep, big block is in the ground");
    const world::LandLevel last = world::land_level(land, 12, centre);
    expect(
        !world::in_ground(land, centre, world::position_of({last.x - 100, -100'000, last.z - 100})),
        "and beyond the last of them there is no ground");
}

void check_spaces() {
    // An L of two boxes: 4 m by 3 m by 2 m, and 2 m by 3 m by 6 m south of its
    // west end.
    const world::Space space = {
        .boxes =
            {
                {.low = {10, 0, 10}, .size = {8, 6, 4}},
                {.low = {10, 0, 14}, .size = {4, 6, 12}},
            },
    };
    const auto at = [](float x, float y, float z) {
        return world::moved(world::position_of(Cell(10, 0, 10)), {x, y, z});
    };
    expect(world::inside(space, at(3.5F, 1.0F, 1.5F)) && world::inside(space, at(1.0F, 1.0F, 7.5F)),
           "a point in either box of a space is inside it");
    expect(!world::inside(space, at(3.5F, 1.0F, 2.5F)) &&
               !world::inside(space, at(1.0F, 3.5F, 1.0F)),
           "a point in the corner the boxes leave, or above them, is not");
    expect(world::inside(space, at(4.0F, 3.0F, 2.0F)), "the faces of a box count as inside");
    expect(!world::inside(space, at(4.25F, 1.0F, 1.0F)) &&
               world::inside(space, at(4.25F, 1.0F, 1.0F), 0.5F) &&
               !world::inside(space, at(4.75F, 1.0F, 1.0F), 0.5F),
           "a margin reaches that far out and no further");
}

void check_dungeon() {
    // The same dungeon in two places is the same pieces, moved.
    const Cell shift = world::first_cell(Sector(60'000, -5, -40'000));
    const world::Dungeon here = world::first_dungeon(world::kFirstDungeonBase);
    const world::Dungeon there = world::first_dungeon(world::kFirstDungeonBase + shift);
    bool same_pieces = here.pieces.size() == there.pieces.size();
    for (std::size_t i = 0; same_pieces && i < here.pieces.size(); ++i) {
        const world::Piece& a = here.pieces.at(i);
        const world::Piece& b = there.pieces.at(i);
        same_pieces = a.shape == b.shape && a.surface == b.surface && a.high == b.high &&
                      a.size == b.size && a.low + shift == b.low;
    }
    expect(same_pieces, "a dungeon moved by whole sectors is the same pieces");
    expect(same(here.start.offset, there.start.offset), "and starts at the same offset");

    // Every piece takes up some space, and no two take up the same space.
    bool sized = true;
    std::size_t overlaps = 0;
    for (std::size_t i = 0; i < here.pieces.size(); ++i) {
        const Cell size = here.pieces.at(i).size;
        sized = sized && size.x > 0 && size.y > 0 && size.z > 0;
        for (std::size_t j = i + 1; j < here.pieces.size(); ++j) {
            overlaps += world::overlap(here.pieces.at(i), here.pieces.at(j)) ? 1 : 0;
        }
    }
    expect(sized, "every piece has a size");
    expect(overlaps == 0, "no two pieces overlap");

    // It is where it was meant to be: across a sector line and across sea level.
    std::set<Sector> sectors;
    for (const world::Piece& piece : here.pieces) {
        sectors.insert(world::sector_of(piece.low));
        sectors.insert(world::sector_of(piece.low + piece.size - Cell(1, 1, 1)));
    }
    expect(sectors.contains(Sector(3, 0, -2)) && sectors.contains(Sector(4, 0, -2)) &&
               sectors.contains(Sector(3, -1, -2)) && sectors.contains(Sector(4, -1, -2)),
           "the first dungeon spans four sectors");

    // Its spaces: the start is out on the field, in none of them, and every
    // place on the circuit below the field is in one.
    const auto spaces_at = [&here](const world::Position& feet) {
        const world::Position middle = world::moved(feet, {0.0F, 0.8F, 0.0F});
        return std::ranges::count_if(here.spaces, [&middle](const world::Space& space) {
            return world::inside(space, middle);
        });
    };
    expect(spaces_at(here.start) == 0, "the start is outside every space");
    expect(here.spaces.size() == 9 && here.open_spaces == 2 && !world::open_to_sky(here, 6) &&
               world::open_to_sky(here, 7) && world::open_to_sky(here, 8),
           "there are nine spaces, the last two open to the sky");
    const float field = here.start.offset.y;
    bool placed = true;
    for (const world::Position& place : here.circuit) {
        const bool below = place.sector.y < here.start.sector.y || place.offset.y < field;
        placed = placed && spaces_at(place) == (below ? 1 : 0);
    }
    expect(placed, "each place on the circuit is in one space, or out on the field");
    bool hollow = true;
    for (const world::Space& space : here.spaces) {
        for (const world::Box& box : space.boxes) {
            const world::Vec3 size = world::to_metres(box.size);
            const world::Position top = world::moved(
                world::position_of(box.low), {size.x * 0.5F, size.y - 0.25F, size.z * 0.5F});
            hollow = hollow && solid_at(here, top) == 0;
        }
    }
    expect(hollow, "the top of every box of every space is empty");
}

// A small map with nothing wrong with it: land that rises from the west
// edge to the middle and falls again to the east edge, so that it meets
// itself there, and a river of three nodes running west down it. `first` is
// the column the river starts in.
world::Map sound_map(std::int32_t first) {
    world::Map map;
    map.seed = 7;
    map.across = 16;
    for (std::int32_t row = 0; row < map.across; ++row) {
        for (std::int32_t column = 0; column < map.across; ++column) {
            const std::int32_t from_edge = std::min(column, map.across - column);
            map.heights.push_back(static_cast<std::int16_t>(10 + (20 * from_edge)));
        }
    }
    const std::int32_t square = world::square_cells(map);
    const std::int32_t west_edge = -(square * (map.across / 2));
    for (std::int32_t node = 0; node < 3; ++node) {
        const std::int32_t column = (first - node + map.across) % map.across;
        map.rivers.push_back({
            .x = west_edge + (column * square) + (square / 2),
            .z = square / 3,
            .height = 300 - (100 * node),
            .flow = static_cast<std::uint32_t>(10 * (node + 1)),
            .down = node < 2 ? static_cast<std::uint32_t>(node + 1) : world::Map::kNone,
            .lake = world::Map::kNone,
        });
    }
    return map;
}

bool finds(const world::Map& map, std::string_view fault) {
    const std::vector<std::string> faults = world::map_faults(map);
    return std::ranges::any_of(
        faults, [&](const std::string& found) { return found.find(fault) != std::string::npos; });
}

void check_map() {
    const world::Map good = sound_map(8);
    expect(world::map_faults(good).empty(), "a sound map has no faults");
    expect(world::map_faults(sound_map(1)).empty(),
           "a river may cross the edge of the grid, since the grid meets itself there");

    world::Map map = good;
    map.rivers[1].height = 400;
    expect(finds(map, "uphill"), "a river that runs uphill is found");
    map = good;
    map.rivers[1].flow = 5;
    expect(finds(map, "loses water"), "a river that loses water is found");
    map = good;
    for (world::Map::Node& node : map.rivers) {
        node.height = 100;
        node.flow = 10;
    }
    map.rivers[2].down = 0;
    expect(finds(map, "ring"), "a river that comes back on itself is found");
    map = good;
    map.rivers[0].x += 5 * world::square_cells(map);
    expect(finds(map, "jumps"), "a river that jumps is found");
    map = good;
    map.lakes.push_back({.x = 0, .z = 0, .level = map.rivers[0].height, .squares = 1});
    map.rivers[0].lake = 0;
    expect(world::map_faults(map).empty(), "a river may run under a lake at the lake's level");
    map.lakes[0].level += 1;
    expect(finds(map, "lake's level"), "a river under a lake but not at its level is found");
    map = good;
    // The first node is in the ninth column of the ninth row.
    map.heights[(8 * 16) + 8] = -5;
    expect(finds(map, "not on land"), "a river under the sea is found");
    map = good;
    map.rivers[0].down = 9;
    expect(finds(map, "nowhere"), "a river that goes to no node is found");

    // A second river straight across the first, between its first two nodes.
    map = good;
    const std::int32_t between = good.rivers[0].x - (world::square_cells(good) / 2);
    for (const std::int32_t side : {-1, 1}) {
        map.rivers.push_back({
            .x = between,
            .z = good.rivers[0].z + (side * (world::square_cells(good) / 2)),
            .height = 300 - (side * 20),
            .flow = 5,
            .down =
                side < 0 ? static_cast<std::uint32_t>(map.rivers.size() + 1) : world::Map::kNone,
            .lake = world::Map::kNone,
        });
    }
    expect(finds(map, "crosses"), "a river that crosses another without meeting it is found");
    map = good;
    for (std::size_t square = 0; square < map.heights.size(); ++square) {
        map.heights[square] = static_cast<std::int16_t>(10 + (20 * (square % 16)));
    }
    expect(finds(map, "edge"), "heights that do not meet across the edge are found");
    map = good;
    map.heights.pop_back();
    expect(!world::map_faults(map).empty(), "a grid of the wrong size is found");

    const std::string path =
        (std::filesystem::temp_directory_path() / "ersatsz-worldcheck.map").string();
    map = good;
    map.lakes.push_back({.x = -3, .z = 4, .level = 50, .squares = 2});
    expect(world::save_map(map, path.c_str()), "a map can be written");
    const std::optional<world::Map> back = world::load_map(path.c_str());
    expect(back && *back == map, "a map reads back as it was written");
    std::filesystem::remove(path);
    expect(!world::load_map(path.c_str()), "a file that is not there is not a map");
}

// The land that is made from a map.
void check_map_land() {
    // A map whose land is a ridge down the middle, 320 m at its highest and
    // falling evenly to 10 m at the east and west edges, where a strip is
    // put under the sea.
    world::Map map = sound_map(8);
    for (std::int32_t row = 0; row < map.across; ++row) {
        map.heights[static_cast<std::size_t>(row) * static_cast<std::size_t>(map.across)] = -100;
    }
    const world::Land land = {
        .centre = world::Cell(0, 0, 0),
        .map = &map,
        .reach = 192,
        .block = 4,
        .levels = 13,
    };
    const std::int32_t square = world::square_cells(map);
    const std::int32_t round = world::kWorldSectors * world::kSectorCells;
    // The middle of the square in a column and row of the map.
    const auto middle = [&](std::int32_t column, std::int32_t row) {
        return world::Cell(((column - (map.across / 2)) * square) + (square / 2), 0,
                           ((row - (map.across / 2)) * square) + (square / 2));
    };
    const auto height = [&](world::Cell at) { return world::land_height(land, at.x, at.z, 1); };

    bool as_mapped = true;
    for (std::int32_t column = 0; column < map.across; ++column) {
        const std::int32_t mapped = map.heights[(5 * static_cast<std::size_t>(map.across)) +
                                                static_cast<std::size_t>(column)];
        as_mapped = as_mapped && height(middle(column, 5)) == mapped * world::kStepsPerMetre;
    }
    expect(as_mapped, "at the middle of a square the ground is as high as the map says");

    // Half way up an even slope, from 70 m at column 3 to 90 m at column 4.
    const world::Cell between(middle(3, 5).x + (square / 2), 0, middle(3, 5).z);
    expect(std::abs(height(between) - (80 * world::kStepsPerMetre)) <= 1,
           "half way between two squares on an even slope the ground is half way up");

    bool gentle = true;
    bool same_round = true;
    for (std::int32_t step = 0; step < 4000; ++step) {
        // Across the lines between squares, and along a slant.
        const world::Cell at(middle(2, 5).x + (step * 1049), 0, middle(2, 5).z + (step * 523));
        const std::int32_t here = height(at);
        gentle = gentle && std::abs(height({at.x + 1, 0, at.z}) - here) < 4 &&
                 std::abs(height({at.x, 0, at.z + 1}) - here) < 4;
        same_round = same_round && height({at.x - round, 0, at.z}) == here &&
                     height({at.x, 0, at.z - round}) == here;
    }
    expect(gentle, "the ground of a map has no steps in it at the lines between squares");
    expect(same_round, "the ground of a map is the same once round the world");

    const world::Cell sea = middle(0, 5);
    const world::Column under = world::land_column(land, sea.x, sea.z, 4);
    expect(under.layers.size() == 1 && under.layers.front().surface == world::Surface::Water &&
               std::ranges::all_of(under.layers.front().tops,
                                   [](std::int32_t top) { return top == 0; }),
           "where a map is under the sea the ground is water, level with the sea");
    const world::Cell hill = middle(7, 5);
    expect(world::land_column(land, hill.x, hill.z, 4).layers.front().surface ==
               world::Surface::Grass,
           "low ground on a map is grass");

    const world::Dungeon level = world::mapped_land(map, hill, 192, 4, 13);
    const world::Land mapped = level.land.value_or(world::Land{});
    expect(mapped.map == &map && level.pieces.empty(),
           "a level in the land of a map has that land and no pieces of its own");
    expect(world::in_ground(mapped, hill, world::moved(level.start, {0.0F, -1.0F, 0.0F})) &&
               !world::in_ground(mapped, hill, world::moved(level.start, {0.0F, 1.0F, 0.0F})),
           "a level in the land of a map starts on its ground");
    const std::vector<world::Piece> ground =
        world::land_ground(mapped, hill.x, hill.z, world::kChunkCells, world::kChunkCells);
    const std::size_t blocks = world::kChunkCells / 4;
    expect(ground.size() == blocks * blocks,
           "a chunk of a map's ground is one piece for each block");
}

} // namespace

int main() {
    try {
        check_sector_ids();
        check_normalizing();
        check_cells_and_distances();
        check_pieces();
        check_ground();
        check_land();
        check_land_ground();
        check_spaces();
        check_dungeon();
        check_map();
        check_map_land();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-worldcheck: %s\n", error.what());
        return 1;
    }
    std::printf("ersatsz-worldcheck: %d of %d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
