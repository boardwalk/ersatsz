// Checks the arithmetic of world coordinates, the pieces placed on the grid
// and the spaces between them: the parts with exact answers that everything
// else leans on.

#include "world/dungeon.h"
#include "world/pieces.h"
#include "world/position.h"
#include "world/spaces.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <optional>
#include <set>
#include <source_location>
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

    // The same holds at the edge of the world as in the middle of it.
    const Sector far(world::kSectorReach - 2, -world::kSectorReach, world::kSectorReach - 1);
    const Position a = {.sector = far, .offset = {255.5F, 0.125F, 3.0F}};
    const Position b = world::moved(a, {1.0F, -0.25F, 0.5F});
    expect(same(b, {.sector = {far.x + 1, far.y - 1, far.z}, .offset = {0.5F, 255.875F, 3.5F}}),
           "moving across sector lines far from home");
    expect(same(world::from_to(a, b), {1.0F, -0.25F, 0.5F}), "and measuring it");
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
    const Cell shift = world::first_cell(Sector(700'000, -5, 900'000));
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
    expect(here.spaces.size() == 7, "there are seven spaces");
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

} // namespace

int main() {
    try {
        check_sector_ids();
        check_normalizing();
        check_cells_and_distances();
        check_pieces();
        check_spaces();
        check_dungeon();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-worldcheck: %s\n", error.what());
        return 1;
    }
    std::printf("ersatsz-worldcheck: %d of %d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
