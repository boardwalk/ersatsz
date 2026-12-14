// Checks the arithmetic of world coordinates, the pieces placed on the grid
// and the spaces between them: the parts with exact answers that everything
// else leans on.

#include "world/beds.h"
#include "world/dungeon.h"
#include "world/land.h"
#include "world/land_cut.h"
#include "world/map.h"
#include "world/map_land.h"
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
#include <limits>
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
    const world::Piece box =
        world::on_grid(world::Shape::Box, {.low = {10, 0, -6}, .size = {4, 2, 3}});
    expect(world::corners(box).size() == 8, "a box has eight corners");
    expect(world::top_at(box, 0.0F, 0.0F) == 1.0F && world::top_at(box, 2.0F, 1.5F) == 1.0F,
           "a box is as high as its space all over");

    // A ramp 4 m long and 2 m high, highest on each side in turn.
    world::Piece ramp = world::on_grid(world::Shape::Ramp, {.low = {0, 0, 0}, .size = {8, 4, 8}});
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
    const world::Piece beside =
        world::on_grid(world::Shape::Box, {.low = {14, 0, -6}, .size = {1, 1, 1}});
    const world::Piece inside =
        world::on_grid(world::Shape::Box, {.low = {13, 1, -4}, .size = {5, 5, 5}});
    expect(!world::overlap(box, beside) && !world::overlap(beside, box), "touching is not overlap");
    expect(world::overlap(box, inside) && world::overlap(inside, box), "sharing a cell is");

    const auto chunks = world::by_chunk({box, beside, inside, ramp});
    expect(chunks.size() == 2 && chunks.at(Cell(0, 0, -32)).size() == 3 &&
               chunks.at(Cell(0, 0, 0)).size() == 1,
           "pieces are grouped by the chunk their lowest corner is in");
}

// Pieces that are turned, and put where no grid has a place.
void check_turned() {
    using world::Vec3;
    // A quarter turn about the upright takes east to north, exactly, and
    // turning back undoes it.
    const world::Turn quarter = {.x = 0, .y = 1, .z = 0, .w = 1};
    expect(world::turned(quarter, {1.0F, 2.0F, 3.0F}) == Vec3(3.0F, 2.0F, -1.0F) &&
               world::turned_back(quarter, {3.0F, 2.0F, -1.0F}) == Vec3(1.0F, 2.0F, 3.0F),
           "a quarter turn is exact, and turning back undoes it");
    expect(world::turned({}, {0.3F, -7.25F, 11.0F}) == Vec3(0.3F, -7.25F, 11.0F),
           "no turn leaves a point where it is");
    // Any turn keeps lengths, and the same numbers twice as big are the
    // same turn.
    const world::Turn odd = {.x = 2, .y = 1, .z = 3, .w = 7};
    const Vec3 point(1.5F, -2.0F, 0.75F);
    const Vec3 moved = world::turned(odd, point);
    const Vec3 again = world::turned({.x = 4, .y = 2, .z = 6, .w = 14}, point);
    const auto length = [](Vec3 v) { return std::sqrt((v.x * v.x) + (v.y * v.y) + (v.z * v.z)); };
    const Vec3 back = world::turned_back(odd, moved) - point;
    expect(std::abs(length(moved) - length(point)) < 1.0e-5F && same(moved, again) &&
               length(back) < 1.0e-5F,
           "a turn keeps lengths, and goes by which way its numbers point, not how big they are");

    // A box 4 m by 1 m by 2 m, a quarter turned, half a metre off any cell's
    // corner each way: it lies north of where it is put, not east.
    world::Piece slab = world::on_grid(world::Shape::Box, {.low = {10, 4, 10}, .size = {8, 2, 4}});
    slab.at = world::moved(slab.at, {0.25F, 0.125F, 0.25F});
    slab.turn = quarter;
    const world::Bounds bounds = world::bounds(slab);
    expect(same(world::from_to(slab.at, bounds.low), {0.0F, 0.0F, -4.0F}) &&
               same(bounds.size, {2.0F, 1.0F, 4.0F}),
           "the bounds of a turned piece are those of its shape, turned");
    const auto at = [&slab](float east, float up, float south) {
        return world::moved(slab.at, {east, up, south});
    };
    expect(world::inside(slab, at(1.0F, 0.5F, -3.0F)) && !world::inside(slab, at(3.0F, 0.5F, 1.0F)),
           "and what is inside it is what is inside its shape, turned");
    // A ramp that rises to its own east rises to the north once it is turned.
    world::Piece ramp = slab;
    ramp.shape = world::Shape::Ramp;
    expect(world::inside(ramp, at(1.0F, 0.7F, -3.5F)) &&
               !world::inside(ramp, at(1.0F, 0.7F, -0.5F)),
           "a turned ramp rises the way it is turned to");
    // The faces of any piece close it: turned, they enclose what its shape
    // holds. Each face stands for a cone from the piece's corner.
    for (const world::Piece& piece : {slab, ramp}) {
        float six_times_volume = 0.0F;
        for (const world::Face& face : world::faces(piece)) {
            for (std::size_t i = 1; i + 1 < face.corners.size(); ++i) {
                const Vec3 a = world::placed(piece, face.corners[0]);
                const Vec3 b = world::placed(piece, face.corners[i]);
                const Vec3 c = world::placed(piece, face.corners[i + 1]);
                const Vec3 out = world::turned(piece.turn, face.out);
                const Vec3 cross((b.y * c.z) - (b.z * c.y), (b.z * c.x) - (b.x * c.z),
                                 (b.x * c.y) - (b.y * c.x));
                const float cone = (a.x * cross.x) + (a.y * cross.y) + (a.z * cross.z);
                // Counted the way that makes the face look outwards.
                const Vec3 ab = b - a;
                const Vec3 ac = c - a;
                const Vec3 normal((ab.y * ac.z) - (ab.z * ac.y), (ab.z * ac.x) - (ab.x * ac.z),
                                  (ab.x * ac.y) - (ab.y * ac.x));
                const bool outwards =
                    (normal.x * out.x) + (normal.y * out.y) + (normal.z * out.z) > 0.0F;
                six_times_volume += outwards ? cone : -cone;
            }
        }
        const float volume = 4.0F * 1.0F * 2.0F * (piece.shape == world::Shape::Ramp ? 0.5F : 1.0F);
        expect(std::abs((six_times_volume / 6.0F) - volume) < 1.0e-4F,
               "the faces of a turned piece enclose as much as its shape holds");
    }
    // Pieces go by their bounds: where they are grouped, and whether they
    // may share space.
    const world::Piece beside =
        world::on_grid(world::Shape::Box, {.low = {11, 4, 11}, .size = {2, 2, 2}});
    expect(!world::overlap(slab, beside) && world::by_chunk({slab}).contains(Cell(0, 0, 0)),
           "a turned piece is where its bounds are");
}

// How many of a dungeon's pieces a point is inside.
std::ptrdiff_t solid_at(const world::Dungeon& dungeon, const world::Position& point) {
    return std::ranges::count_if(dungeon.pieces, [&point](const world::Piece& piece) {
        const world::Vec3 at = world::turned_back(piece.turn, world::from_to(piece.at, point));
        const world::Vec3 size = piece.size;
        return at.x > 0.0F && at.x < size.x && at.z > 0.0F && at.z < size.z && at.y > 0.0F &&
               at.y < world::top_at(piece, at.x, at.z);
    });
}

void check_ground() {
    // A block of ground 2 m square in a space 2 m high. Its corners are at
    // 0.5 m, 1 m, 1 m and 2 m: north-west, north-east, south-west, south-east.
    const world::Piece block = world::ground_on_grid({.low = {0, 0, 0}, .size = {4, 4, 4}},
                                                     {128, 256, 256, 512}, world::Surface::Stone);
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
    wedge.tops = {0.0F, 1.0F, 0.0F, 1.0F};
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
        // Blocks of ground are built on the grid: in cells and steps they are
        // whole numbers.
        const Cell low = world::cell_of(piece.at);
        const auto across = static_cast<std::int32_t>(std::lround(piece.size.x / world::kCellSize));
        if (piece.shape != world::Shape::Ground || low.x + across > centre.x + 16) {
            continue;
        }
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::int32_t x = low.x + (corner % 2 == 0 ? 0 : across);
            const std::int32_t z = low.z + (corner < 2 ? 0 : across);
            tops[{x, z}].insert(
                (low.y * world::kStepsPerCell) +
                static_cast<std::int32_t>(std::lround(piece.tops.at(corner) *
                                                      static_cast<float>(world::kStepsPerMetre))));
        }
    }
    const bool agree =
        std::ranges::all_of(tops, [](const auto& corner) { return corner.second.size() == 1; });
    expect(!tops.empty() && agree,
           "blocks of ground agree on the height of every corner they share");
}

// Every size of block a land is drawn in sits on the corners of the next
// size's blocks, is round the place it is drawn round to within a step, and
// moves a step of its own blocks at a time.
void check_levels(const world::Land& land, Cell centre) {
    bool on_corners = true;
    bool round_it = true;
    bool steps = true;
    for (const Cell round : {centre, centre + Cell(1237, 0, -8911), Cell(-33'000'001, 0, 17)}) {
        for (std::int32_t size = 0; size + 1 < land.levels; ++size) {
            const world::LandLevel here = world::land_level(land, size, round);
            const world::LandLevel next = world::land_level(land, size + 1, round);
            const std::int32_t step = world::kLevelStep * here.block;
            const std::int32_t reach = (here.blocks * here.block) / 2;
            on_corners = on_corners &&
                         world::floor_divide(here.x, next.block) * next.block == here.x &&
                         world::floor_divide(here.z, next.block) * next.block == here.z;
            round_it = round_it && round.x - (here.x + reach) >= 0 &&
                       round.x - (here.x + reach) < step && round.z - (here.z + reach) >= 0 &&
                       round.z - (here.z + reach) < step;
            const world::LandLevel moved =
                world::land_level(land, size, round + Cell(step, 0, -step));
            steps = steps && moved.x == here.x + step && moved.z == here.z - step;
        }
    }
    // A land drawn in several sizes of block reaches a whole number of the
    // steps it moves by, and four at least, whatever it was asked to reach:
    // with fewer, a size could end beyond where the next has begun to turn
    // into its far form.
    const std::int32_t step = world::kLevelStep * 4;
    expect(
        world::trial_land(centre, 768, 4, 11).land.value_or(world::Land{}).reach == 768 &&
            world::trial_land(centre, 700, 4, 11).land.value_or(world::Land{}).reach == 768 &&
            world::trial_land(centre, 10, 4, 11).land.value_or(world::Land{}).reach == 4 * step &&
            world::trial_land(centre, 768, 8, 11).land.value_or(world::Land{}).reach == 8 * step &&
            world::trial_land(centre, 100, 4, 1).land.value_or(world::Land{}).reach == 100,
        "a land in several sizes of block reaches a whole number of steps");
    expect(on_corners, "every size of block sits on the corners of the next size's blocks");
    expect(round_it && steps,
           "the land is drawn round a place to within a step, and moves a step at a time");
}

// Whatever size of block the ground is made of, the cave is hollow, the mound
// over it is solid, and asking the land whether a point is in the ground
// gives the answer that the pieces give.
void check_land_ground() {
    const Cell centre(6000, 0, 2000);
    for (const std::int32_t size : {2, 4, 8}) {
        const world::Dungeon wide = world::trial_land(centre, 768, size, 11);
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
    const world::Dungeon wide = world::trial_land(centre, 768, 4, 11);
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

    check_levels(land, centre);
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
                      a.size == b.size && a.turn == b.turn &&
                      world::cell_of(a.at) + shift == world::cell_of(b.at) &&
                      same(a.at.offset, b.at.offset);
    }
    expect(same_pieces, "a dungeon moved by whole sectors is the same pieces");
    expect(same(here.start.offset, there.start.offset), "and starts at the same offset");

    // Every piece takes up some space, and no two take up the same space.
    bool sized = true;
    std::size_t overlaps = 0;
    for (std::size_t i = 0; i < here.pieces.size(); ++i) {
        const world::Vec3 size = here.pieces.at(i).size;
        sized = sized && size.x > 0.0F && size.y > 0.0F && size.z > 0.0F;
        for (std::size_t j = i + 1; j < here.pieces.size(); ++j) {
            overlaps += world::overlap(here.pieces.at(i), here.pieces.at(j)) ? 1 : 0;
        }
    }
    expect(sized, "every piece has a size");
    expect(overlaps == 0, "no two pieces overlap");

    // It is where it was meant to be: across a sector line and across sea level.
    std::set<Sector> sectors;
    for (const world::Piece& piece : here.pieces) {
        // Its lowest corner, and just inside its highest.
        const world::Bounds bounds = world::bounds(piece);
        sectors.insert(bounds.low.sector);
        sectors.insert(
            world::moved(bounds.low, bounds.size - world::Vec3(0.25F, 0.25F, 0.25F)).sector);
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

// A map with nothing wrong with it: one column of squares is under the sea,
// the thirteenth, and the water of every other square runs west to it, all
// the way round the world for most of them, from land that is 20 m higher
// for each square further up. A river of three nodes runs west down the
// ninth row. `first` is the column the river starts in, and `across` how
// many squares the grid has each way.
constexpr std::int32_t kSeaColumn = 12;
constexpr std::uint8_t kWest = 4;
world::Map sound_map(std::int32_t first, std::int32_t across = 16) {
    world::Map map;
    map.seed = 7;
    map.across = across;
    for (std::int32_t row = 0; row < map.across; ++row) {
        for (std::int32_t column = 0; column < map.across; ++column) {
            const std::int32_t upstream = (column - kSeaColumn + map.across) % map.across;
            const bool sea = upstream == 0;
            map.heights.push_back(static_cast<std::int16_t>(sea ? -100 : 10 + (20 * upstream)));
            map.down.push_back(sea ? world::Map::kNoWay : kWest);
            map.relief.push_back(0);
            map.shaped.push_back(sea ? world::Map::Shaped::Laid : world::Map::Shaped::Water);
            // No beds: rock of one kind all the way up, with rain enough
            // for soil.
            map.raised.push_back(0);
            map.cover.push_back(0);
            map.sediment.push_back(0);
            map.rain.push_back(50);
        }
    }
    for (std::int32_t node = 0; node < 3; ++node) {
        const world::MapPlace place = world::water_place(map.seed, map.across, first - node, 8);
        map.rivers.push_back({
            .x = place.x,
            .z = place.z,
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
    map = good;
    map.relief.clear();
    expect(finds(map, "for every square"), "a map with no relief for its squares is found");

    // The water of the squares themselves.
    const auto square = [](std::int32_t column, std::int32_t row) {
        return (static_cast<std::size_t>(row) * 16) + static_cast<std::size_t>(column);
    };
    map = good;
    map.down[square(kSeaColumn + 1, 3)] = 0;
    expect(finds(map, "in a ring"), "water that runs in a ring is found");
    map = good;
    map.down[square(kSeaColumn, 3)] = kWest;
    expect(finds(map, "the sea's goes somewhere"), "sea whose water goes somewhere is found");
    map = good;
    map.down[square(4, 4)] = 3;
    map.down[square(3, 4)] = 1;
    expect(finds(map, "crosses the water of another"),
           "water that crosses other water corner to corner is found");
    map = good;
    map.rivers[1].x += 1;
    expect(finds(map, "not at the water of its square"),
           "a river that is not at the water of its square is found");
    map = good;
    map.down[square(8, 8)] = 2;
    expect(finds(map, "does not go the way"),
           "a river that does not go the way its square's water goes is found");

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
// Where the water of a square of a map is.
world::Cell water(const world::Map& map, std::int32_t column, std::int32_t row) {
    const world::MapPlace place = world::water_place(map.seed, map.across, column, row);
    return {place.x, 0, place.z};
}

// A map with ridges 300 m high between its valleys.
world::Map hilly_map() {
    world::Map hilly = sound_map(8);
    for (std::size_t square = 0; square < hilly.heights.size(); ++square) {
        hilly.relief[square] = hilly.heights[square] > 0 ? 30 : 0;
    }
    return hilly;
}

void check_map_valleys() {
    const auto mapped_steps = [](const world::Map& map, std::int32_t column, std::int32_t row) {
        const std::size_t at =
            (static_cast<std::size_t>(row) * static_cast<std::size_t>(map.across)) +
            static_cast<std::size_t>(column);
        return map.heights[at] * world::kStepsPerMetre;
    };
    // Near enough: an eighth of a metre.
    constexpr std::int32_t kNear = world::kStepsPerMetre / 8;

    expect(!world::makes_land(world::Map{}), "a map with no squares does not make land");

    const world::MapLand hills(hilly_map());
    const world::Map& map = hills.map();
    const auto height = [&](world::Cell at, std::int32_t block = 1) {
        return hills.height(at.x, at.z, block);
    };

    bool as_mapped = true;
    bool any_block = true;
    for (std::int32_t column = 0; column < map.across; ++column) {
        const world::Cell at = water(map, column, 5);
        as_mapped = as_mapped && std::abs(height(at) - mapped_steps(map, column, 5)) <= kNear;
        any_block =
            any_block && height(at, 64) == height(at) && height(at, 1'048'576) == height(at);
    }
    expect(as_mapped, "at the water of a square the ground is as high as the map says");
    expect(any_block, "on the water of a square the ground is the same in any size of block");

    // Down the valley from the water of column 4 to that of column 3, which
    // is 20 m lower, by way of where the valley bends on the edge between
    // the two squares: it falls evenly all the way.
    const world::Cell upper = water(map, 4, 5);
    const world::Cell lower = water(map, 3, 5);
    const world::MapPlace bend = hills.valley_bend(4, 5);
    const double first =
        std::hypot(static_cast<double>(bend.x - upper.x), static_cast<double>(bend.z - upper.z));
    const double second =
        std::hypot(static_cast<double>(lower.x - bend.x), static_cast<double>(lower.z - bend.z));
    const double at_bend =
        mapped_steps(map, 4, 5) -
        ((mapped_steps(map, 4, 5) - mapped_steps(map, 3, 5)) * first / (first + second));
    expect(bend.x == world::floor_divide(upper.x, world::square_cells(map)) *
                         world::square_cells(map) &&
               std::abs(height({bend.x, 0, bend.z}) - static_cast<std::int32_t>(at_bend)) <= kNear,
           "a valley of the map bends on the edge of its square, and falls evenly to there");
    const world::Cell part_way((upper.x + bend.x) / 2, 0, (upper.z + bend.z) / 2);
    const world::Cell further((bend.x + lower.x) / 2, 0, (bend.z + lower.z) / 2);
    expect(height(part_way) < height(upper) && height(part_way) > height({bend.x, 0, bend.z}) &&
               height(further) < height({bend.x, 0, bend.z}) && height(further) > height(lower),
           "a valley of the map falls all the way from one square's water to the next");

    // From the valley of one row to the valley of the next, in the same
    // column: up to a ridge and down again. In blocks too big to tell the
    // smaller valleys, it is up all the way and then down all the way.
    const world::Cell north = water(map, 4, 5);
    const world::Cell south = water(map, 4, 6);
    constexpr std::int32_t kBig = 4'194'304;
    std::int32_t highest = 0;
    std::int32_t turns = 0;
    std::int32_t before = height(north, kBig);
    bool rising = true;
    for (std::int32_t step = 1; step <= 200; ++step) {
        const world::Cell at(north.x + (((south.x - north.x) * step) / 200), 0,
                             north.z + (((south.z - north.z) * step) / 200));
        const std::int32_t here = height(at, kBig);
        highest = std::max(highest, here);
        if ((here > before) != rising && here != before) {
            rising = !rising;
            turns += 1;
        }
        before = here;
    }
    expect(turns == 1 && highest > mapped_steps(map, 4, 5) + (100 * world::kStepsPerMetre) &&
               highest < mapped_steps(map, 4, 5) + (300 * world::kStepsPerMetre),
           "between two valleys of the map the ground rises to one ridge and falls again");

    // With no relief the ground between two valleys at one height is level.
    const world::MapLand flat(sound_map(8));
    const world::Cell between((north.x + south.x) / 2, 0, (north.z + south.z) / 2);
    expect(std::abs(flat.height(between.x, between.z, 1) - mapped_steps(map, 4, 5)) <=
               2 * world::kStepsPerMetre,
           "with no relief the ground between two valleys at one height is level with them");
}

// The steep map of check_map_ground, with or without beds in its rock: with
// them, the top of the old rock is 3,000 m over each square's water, which
// is higher than any of the ground, and the beds go all the way down.
world::Map steep_map(bool beds) {
    world::Map steep = sound_map(8, 1024);
    for (std::size_t square = 0; square < steep.heights.size(); ++square) {
        if (steep.heights[square] > 0) {
            steep.relief[square] = 255;
            steep.shaped[square] = static_cast<world::Map::Shaped>(
                (square / static_cast<std::size_t>(steep.across)) % 3);
            if (beds) {
                steep.raised[square] = static_cast<std::int16_t>(steep.heights[square] + 3000);
                steep.cover[square] = 255;
            }
        }
    }
    return steep;
}

void check_map_ground() {
    const std::int32_t round = world::kWorldSectors * world::kSectorCells;
    // A map of squares 32 km across, with the highest ridges there can be
    // and a row each of ground that water cut, that ice cut and that was
    // laid down, over and over: so that every size of valley has some
    // height to it.
    const world::MapLand peaks(steep_map(false));
    const world::MapLand again(peaks.map());
    expect(peaks.smaller_sizes() == 5 && peaks.apart(5) == 64,
           "the smallest valleys of a map's land are 32 m apart");
    const std::int32_t square = world::square_cells(peaks.map());
    // Stretches of ground that cross the lines between squares and between
    // the cells of every lattice, on a slant.
    std::vector<world::Cell> places;
    for (const std::int32_t start : {0, 3, 7}) {
        const world::Cell corner = water(peaks.map(), 20 + start, 30 + start);
        for (std::int32_t step = 0; step < 400; ++step) {
            places.emplace_back(corner.x + (square / 2) - 4000 + (step * 37), 0,
                                corner.z + (square / 2) - 2000 + (step * 11));
        }
    }
    std::int32_t steepest = 0;
    std::int32_t tallest = 0;
    std::int32_t lowest = std::numeric_limits<std::int32_t>::max();
    bool same_round = true;
    std::vector<std::int32_t> heights;
    for (const world::Cell at : places) {
        const std::int32_t here = peaks.height(at.x, at.z, 1);
        heights.push_back(here);
        steepest = std::max({
            steepest,
            std::abs(peaks.height(at.x + 1, at.z, 1) - here),
            std::abs(peaks.height(at.x, at.z + 1, 1) - here),
        });
        tallest = std::max(tallest, here);
        lowest = std::min(lowest, here);
        same_round = same_round && peaks.height(at.x - round, at.z, 1) == here &&
                     peaks.height(at.x, at.z - round, 1) == here;
    }
    // Half a metre along and never as much as two metres up or down: steep
    // ground has that, and a break in the ground would have a good deal
    // more.
    expect(steepest < 2 * world::kStepsPerMetre && tallest - lowest > 500 * world::kStepsPerMetre,
           "the ground of a map has hills in it and no breaks");
    expect(same_round, "the ground of a map is the same once round the world");
    // The same ground from another land of the same map, asked for the
    // other way about and with other things asked for between.
    bool same_again = true;
    for (std::size_t back = places.size(); back > 0; --back) {
        const world::Cell at = places[back - 1];
        same_again = same_again && again.height(at.x + 100'000, at.z, 16) ==
                                       peaks.height(at.x + 100'000, at.z, 16);
        same_again = same_again && again.height(at.x, at.z, 1) == heights[back - 1];
    }
    expect(same_again, "the ground of a map does not depend on the order it is asked for in");
}

// The beds of rock, on their own.
void check_beds() {
    constexpr std::uint64_t kSeed = 7;
    bool rising = true;
    bool walls_right = true;
    bool near_smooth = true;
    bool hard_under = true;
    std::int32_t walls = 0;
    for (const world::BedStack& stack : {world::kSmallBeds, world::kGreatBeds}) {
        std::int64_t before = world::stepped(stack, kSeed, -3000 * world::kBedMetre).height;
        // A quarter of a metre at a time, up through three kilometres of
        // rock.
        constexpr std::int64_t kStep = world::kBedMetre / 4;
        for (std::int64_t smooth = (-3000 * world::kBedMetre) + kStep; smooth < 0;
             smooth += kStep) {
            const world::Stepped found = world::stepped(stack, kSeed, smooth);
            rising = rising && found.height >= before;
            near_smooth = near_smooth && std::abs(found.height - smooth) <= stack.most;
            if (found.height - before > world::kBedMetre) {
                // A wall: as high as the hard bed that has just been come
                // up over is thick.
                walls += 1;
                walls_right = walls_right && found.bedded &&
                              std::abs((found.height - before) - found.bed_thick) <= 2 * kStep &&
                              found.bed_thick == world::hard_bed(stack, kSeed, found.period - 1) &&
                              found.above < kStep;
            }
            if (found.bedded) {
                hard_under = hard_under && world::hard_at(stack, kSeed, found.bed_bottom) &&
                             !world::hard_at(stack, kSeed, found.bed_bottom - 1);
            }
            before = found.height;
        }
    }
    expect(rising, "ground with beds in it never falls where the smooth ground rises");
    expect(walls > 20 && walls_right,
           "where the smooth ground comes up over a hard bed there is a wall as high as the bed "
           "is thick");
    expect(near_smooth, "ground with beds in it is never further from the smooth ground than a "
                        "bed is thick");
    expect(hard_under, "the bed that a wall is made of is hard, and what is under it is not");

    // With hollows under the beds' edges, a wall is higher by its hollow,
    // and the ground at its foot is the hollow's floor.
    constexpr world::Hollows kHollows = {
        .least = 3 * world::kBedMetre,
        .most = 12 * world::kBedMetre,
    };
    bool hollowed_right = true;
    bool still_rising = true;
    std::int32_t hollowed_walls = 0;
    for (const world::BedStack& stack : {world::kSmallBeds, world::kGreatBeds}) {
        constexpr std::int64_t kStep = world::kBedMetre / 4;
        std::int64_t before =
            world::stepped(stack, kSeed, -3000 * world::kBedMetre, kHollows).height;
        for (std::int64_t smooth = (-3000 * world::kBedMetre) + kStep; smooth < 0;
             smooth += kStep) {
            const world::Stepped found = world::stepped(stack, kSeed, smooth, kHollows);
            still_rising = still_rising && found.height >= before;
            if (found.height - before > world::kBedMetre) {
                hollowed_walls += 1;
                const std::int64_t floor = found.bed_bottom - found.hollow;
                hollowed_right = hollowed_right && found.bedded && found.hollow >= kHollows.least &&
                                 found.hollow <= kHollows.most && before <= floor &&
                                 floor - before <= 2 * kStep;
            }
            before = found.height;
        }
    }
    expect(still_rising, "ground with hollows under its beds never falls where the smooth ground "
                         "rises");
    expect(hollowed_walls > 20 && hollowed_right,
           "the ground at the foot of a wall is the floor of the hollow under the bed");
}

// Beds in the ground of a map.
void check_map_beds() {
    const world::MapLand bedded(steep_map(true));
    const world::MapLand plain(steep_map(false));
    world::Map buried_map = steep_map(true);
    std::ranges::fill(buried_map.sediment, std::uint8_t{255});
    const world::MapLand buried(std::move(buried_map));
    const world::Cell corner = water(bedded.map(), 20, 30);
    const std::int32_t square = world::square_cells(bedded.map());

    // Up a hillside, a cell at a time.
    std::int32_t highest_wall = 0;
    world::Cell wall = corner;
    bool smooth_same = true;
    bool no_walls_buried = true;
    for (std::int32_t step = 0; step < 6000; ++step) {
        const world::Cell at(corner.x + (square / 2) - 3000 + step, 0,
                             corner.z + (square / 3) + (step / 3));
        const world::MapLand::Ground here = bedded.ground(at.x, at.z, 1);
        const world::MapLand::Ground next = bedded.ground(at.x + 1, at.z, 1);
        smooth_same = smooth_same && here.smooth == plain.height(at.x, at.z, 1);
        no_walls_buried = no_walls_buried && buried.height(at.x, at.z, 1) == here.smooth;
        if (std::abs(next.top - here.top) > highest_wall) {
            highest_wall = std::abs(next.top - here.top);
            wall = at;
        }
    }
    expect(smooth_same, "beds do not move the ground that the rock would have if it were all "
                        "one kind");
    expect(highest_wall > 4 * world::kStepsPerMetre, "a hillside with beds in it has a wall in it");
    expect(no_walls_buried, "under what water laid down the beds do not show");

    // Round the highest wall. A column of a map's ground is one slope
    // whatever walls cross it: the walls are cut into what is drawn and
    // stood on, see check_stood_on.
    const world::Land land = {
        .centre = wall,
        .map = &bedded,
        .reach = 192,
        .block = 2,
        .levels = 13,
    };
    const world::Cell from((world::floor_divide(wall.x, 16) * 16) - 64, 0,
                           (world::floor_divide(wall.z, 16) * 16) - 64);
    const std::vector<world::Column> columns =
        world::land_columns(land, from.x, from.z, 128, 128, 2);
    // A sheet of the same ground is the same columns, with how high the top
    // of the ground is at every corner, nothing hollowed out; and without
    // its hollows, every column of it is one layer that high.
    const world::LandSheet sheet = world::land_sheet(land, from.x, from.z, 128, 128, 2, true);
    const world::LandSheet plain_sheet =
        world::land_sheet(land, from.x, from.z, 128, 128, 2, false);
    bool same_columns =
        sheet.columns.size() == columns.size() && sheet.tops.size() == std::size_t{65} * 65;
    bool one_layer = plain_sheet.tops == sheet.tops;
    for (std::size_t index = 0; index < columns.size() && same_columns; ++index) {
        same_columns = sheet.columns[index].layers.size() == columns[index].layers.size();
        const world::Column& plain_column = plain_sheet.columns[index];
        const std::size_t line = index / 64;
        const std::size_t place = index % 64;
        one_layer =
            one_layer && plain_column.layers.size() == 1 &&
            plain_column.layers[0].tops == std::array{
                                               plain_sheet.tops[(line * 65) + place],
                                               plain_sheet.tops[((line + 1) * 65) + place],
                                               plain_sheet.tops[(line * 65) + place + 1],
                                               plain_sheet.tops[((line + 1) * 65) + place + 1],
                                           };
    }
    expect(same_columns && one_layer,
           "a sheet of ground has the columns and the height of every corner, and every column "
           "of a map's ground is one layer that high");
}

void check_terraces() {
    constexpr std::uint64_t kSeed = 7;
    const world::Hollows hollows{.least = 2 * world::kBedMetre, .most = 8 * world::kBedMetre};
    const world::Bedding both{.seed = kSeed, .hollows = hollows, .small = true};
    const world::Bedding great{.seed = kSeed, .hollows = hollows, .small = false};
    constexpr std::int64_t kFrom = -3000 * world::kBedMetre;
    constexpr std::int64_t kTo = -200 * world::kBedMetre;

    // Up through the rock, half a metre at a time.
    bool rising = true;
    bool own_ground = true;
    world::Terrace before = world::terrace_at(both, kFrom);
    for (std::int64_t smooth = kFrom; smooth < kTo; smooth += world::kBedMetre / 2) {
        const world::Terrace on = world::terrace_at(both, smooth);
        rising = rising && on >= before;
        before = on;
        const world::Stepped first = world::stepped(world::kGreatBeds, kSeed, smooth, hollows);
        const world::Stepped second =
            world::stepped(world::kSmallBeds, kSeed, first.height, hollows);
        own_ground =
            own_ground && world::terrace_ground(both, on, smooth) == second.height &&
            world::terrace_ground(great, world::terrace_at(great, smooth), smooth) == first.height;
    }
    expect(rising, "going up, the smooth ground goes from each terrace to one that is more");
    expect(own_ground, "the ground of the terrace a place is on is the ground the beds make "
                       "there: the great beds, and the small beds in what they leave");

    const std::vector<world::BedEdge> edges = world::bed_edges(both, kFrom, kTo);
    bool changes = true;
    bool in_order = true;
    bool well_made = true;
    std::int32_t walls = 0;
    std::int32_t bends = 0;
    std::vector<std::int64_t> great_at;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const world::BedEdge& edge = edges[i];
        changes = changes && world::terrace_at(both, edge.at - 1) == edge.below &&
                  world::terrace_at(both, edge.at) == edge.above && edge.below < edge.above;
        in_order =
            in_order && (i == 0 || (edges[i - 1].above == edge.below && edges[i - 1].at < edge.at));
        // The wall is as high as the ground jumps there, give or take what
        // the ground rises in one part of a metre; and the bottom of its bed
        // is somewhere up it.
        const std::int64_t jump = world::terrace_ground(both, edge.above, edge.at) -
                                  world::terrace_ground(both, edge.below, edge.at - 1);
        well_made = well_made && edge.foot <= edge.roof && edge.roof <= edge.lip &&
                    std::abs((edge.lip - edge.foot) - jump) <= 4;
        walls += edge.lip > edge.foot ? 1 : 0;
        bends += edge.lip == edge.foot ? 1 : 0;
        if (edge.great) {
            great_at.push_back(edge.at);
        }
    }
    expect(edges.size() > 30 && changes,
           "an edge is at the lowest the smooth ground is on the terrace above it");
    expect(in_order && edges.front().below == world::terrace_at(both, kFrom) &&
               edges.back().above == world::terrace_at(both, kTo),
           "the edges between two heights are every one of them, lowest first");
    expect(well_made, "the wall at an edge is as high as the ground jumps there");
    expect(walls > 10 && bends > 3,
           "an edge with a hard bed is a wall, and one with none is only a bend in the ground");

    bool between = true;
    for (std::int64_t smooth = kFrom; smooth < kTo; smooth += 7 * world::kBedMetre) {
        const world::Terrace on = world::terrace_at(both, smooth);
        const world::BedEdge under = world::edge_under(both, smooth);
        const world::BedEdge over = world::edge_over(both, smooth);
        between = between && under.at <= smooth && smooth < over.at && under.above == on &&
                  over.below == on;
    }
    expect(between, "a place on a terrace is between the edge under the terrace and the edge "
                    "over it");

    std::vector<std::int64_t> alone_at;
    for (const world::BedEdge& edge : world::bed_edges(great, kFrom, kTo)) {
        alone_at.push_back(edge.at);
    }
    expect(great_at.size() > 2 && great_at == alone_at,
           "the walls of the great beds stand where they do whether or not the small beds are "
           "there");
}

// A stretch of a map's land in blocks of one size, to cut the squares of.
struct CutField {
    const world::MapLand* land = nullptr;
    std::int32_t block = 0;
    std::int32_t across = 0;
    world::LandSheet sheet;

    CutField(const world::MapLand& map, world::Cell corner, std::int32_t blocks, std::int32_t size)
        : land(&map), block(size), across(blocks),
          sheet(world::land_corners(map, corner.x - size, corner.z - size, (blocks + 2) * size,
                                    (blocks + 2) * size, size)) {}

    [[nodiscard]] const world::MapLand::Ground& ground(std::int32_t i, std::int32_t j) const {
        return sheet
            .grounds[(static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(across + 3)) +
                     static_cast<std::size_t>(j + 1)];
    }

    [[nodiscard]] world::LandSquare square(std::int32_t i, std::int32_t j) const {
        world::LandSquare made{.corners = {}, .rise = {}, .block = block};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::int32_t at_i = i + static_cast<std::int32_t>(corner % 2);
            const std::int32_t at_j = j + static_cast<std::int32_t>(corner / 2);
            made.corners.at(corner) = &ground(at_i, at_j);
            made.rise.at(corner) = world::bed_rise(ground(at_i - 1, at_j), ground(at_i + 1, at_j),
                                                   ground(at_i, at_j - 1), ground(at_i, at_j + 1));
        }
        return made;
    }

    // How many steps a square is across.
    [[nodiscard]] std::int32_t steps() const {
        return block * world::kStepsPerCell;
    }
};

// One of the four sides of a square.
enum class Edge : std::uint8_t { West, East, North, South };

// How far along a side of a square a place on the square is, if it is on
// that side: the square is `far` steps across.
std::optional<std::int32_t> along(Edge side, std::int32_t far, std::int32_t x, std::int32_t z) {
    switch (side) {
    case Edge::West:
        return x == 0 ? std::optional(z) : std::nullopt;
    case Edge::East:
        return x == far ? std::optional(z) : std::nullopt;
    case Edge::North:
        return z == 0 ? std::optional(x) : std::nullopt;
    case Edge::South:
        break;
    }
    return z == far ? std::optional(x) : std::nullopt;
}

using Heights = std::set<std::pair<std::int32_t, std::int32_t>>;

// What a square that is all one slope has along one of its sides: its
// corners there, as how far along the side and how high.
Heights corners_along(const world::LandSquare& square, std::int32_t far, Edge side) {
    Heights found;
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const std::optional<std::int32_t> at =
            along(side, far, corner % 2 == 1 ? far : 0, corner >= 2 ? far : 0);
        if (at) {
            found.emplace(*at, std::max(square.corners.at(corner)->top, 0));
        }
    }
    return found;
}

// What a square has along one of its sides: every corner of its ground, its
// floors and its roofs there, as how far along the side and how high.
Heights along_side(const CutField& field, std::int32_t i, std::int32_t j, Edge side, bool hollows) {
    const world::LandSquare square = field.square(i, j);
    if (!world::may_be_cut(square, hollows)) {
        return corners_along(square, field.steps(), side);
    }
    Heights found;
    for (const world::CutPart& part : world::cut_square(*field.land, square, hollows).parts) {
        for (const world::CutNode& node : part.nodes) {
            const std::optional<std::int32_t> at = along(side, field.steps(), node.x, node.z);
            if (!at) {
                continue;
            }
            found.emplace(*at, node.top);
            found.emplace(*at, part.hollow ? node.floor : node.top);
            found.emplace(*at, part.hollow ? node.roof : node.top);
        }
    }
    return found;
}

// What was found of the cut squares of a field.
struct CutsFound {
    std::int32_t cut = 0;
    std::int32_t walls = 0;
    std::int32_t backs = 0;
    std::int32_t hollows = 0;
    bool covered = true;
    bool walls_right = true;
    bool hollows_right = true;
    bool lines_meet = true;
    bool lines_placed = true;
};

// Whether the parts of a cut square meet along the lines of its edges as
// they should: at a bend the ground above comes down to the ground below,
// and at a wall the floor of the hollow, if there is one, is the ground
// below carried in.
bool meets_on_lines(const world::CutSquare& cut) {
    // How high the ground below each edge is at each place on its line.
    std::map<std::array<std::int32_t, 3>, std::int32_t> below;
    for (const world::CutPart& part : cut.parts) {
        for (const world::CutNode& node : part.nodes) {
            if (node.edge >= 0 &&
                cut.edges[static_cast<std::size_t>(node.edge)].below == part.terrace) {
                below[{node.edge, node.x, node.z}] = node.top;
            }
        }
    }
    bool meet = true;
    for (const world::CutPart& part : cut.parts) {
        for (const world::CutNode& node : part.nodes) {
            const auto under = below.find({node.edge, node.x, node.z});
            if (node.edge < 0 || under == below.end() ||
                cut.edges[static_cast<std::size_t>(node.edge)].above != part.terrace) {
                continue;
            }
            const world::BedEdge& edge = cut.edges[static_cast<std::size_t>(node.edge)];
            meet = meet && node.top >= under->second &&
                   (edge.lip != edge.foot || node.top == under->second) &&
                   (!part.hollow || node.floor == under->second);
        }
    }
    return meet;
}

// Whether a place on a side of a square, on the line of an edge, is where
// the smooth ground of the beds passes the height of the edge, going evenly
// from one corner of the side to the other: within a step of there.
bool where_ground_passes(const world::LandSquare& square, std::int64_t far, Edge side,
                         std::int64_t along_side, std::int64_t level) {
    // The two corners the side runs between.
    constexpr std::array<std::array<std::size_t, 2>, 4> ends = {
        std::array<std::size_t, 2>{0, 2},
        std::array<std::size_t, 2>{1, 3},
        std::array<std::size_t, 2>{0, 1},
        std::array<std::size_t, 2>{2, 3},
    };
    const auto first = static_cast<double>(
        square.corners.at(ends.at(static_cast<std::size_t>(side))[0])->bed_smooth);
    const auto second = static_cast<double>(
        square.corners.at(ends.at(static_cast<std::size_t>(side))[1])->bed_smooth);
    const auto at = [&](std::int64_t t) {
        return first + (((second - first) * static_cast<double>(t)) / static_cast<double>(far));
    };
    const double before = at(along_side - 1);
    const double after = at(along_side + 1);
    const auto height = static_cast<double>(level);
    return std::min(before, after) - 1.0 <= height && height <= std::max(before, after) + 1.0;
}

// Whether the lines of a cut square's edges cross its sides where they
// should.
bool lines_where_ground_passes(const CutField& field, const world::LandSquare& square,
                               const world::CutSquare& cut) {
    bool placed = true;
    for (const world::CutPart& part : cut.parts) {
        for (const world::CutNode& node : part.nodes) {
            for (const Edge side : {Edge::West, Edge::East, Edge::North, Edge::South}) {
                const std::optional<std::int32_t> at = along(side, field.steps(), node.x, node.z);
                // Not the corners of the square, which are on two sides.
                if (node.edge >= 0 && at && *at != 0 && *at != field.steps()) {
                    placed = placed &&
                             where_ground_passes(square, field.steps(), side, *at,
                                                 cut.edges[static_cast<std::size_t>(node.edge)].at);
                }
            }
        }
    }
    return placed;
}

void look_at_cut(const CutField& field, std::int32_t i, std::int32_t j, bool hollows,
                 CutsFound& found) {
    const world::LandSquare square = field.square(i, j);
    if (!world::may_be_cut(square, hollows)) {
        return;
    }
    found.cut += 1;
    const world::CutSquare cut = world::cut_square(*field.land, square, hollows);
    const std::int64_t far = field.steps();
    // Its parts cover it once over.
    std::int64_t twice = 0;
    for (const world::CutPart& part : cut.parts) {
        for (std::size_t k = 0; k < part.nodes.size(); ++k) {
            const world::CutNode& here = part.nodes[k];
            const world::CutNode& next = part.nodes[(k + 1) % part.nodes.size()];
            twice += (std::int64_t{here.x} * next.z) - (std::int64_t{next.x} * here.z);
            found.hollows_right =
                found.hollows_right &&
                (!part.hollow || (here.floor <= here.roof && here.roof <= here.top));
        }
        found.hollows += part.hollow ? 1 : 0;
    }
    found.covered = found.covered && std::abs(twice) == 2 * far * far;
    found.lines_meet = found.lines_meet && meets_on_lines(cut);
    found.lines_placed = found.lines_placed && lines_where_ground_passes(field, square, cut);
    const bool full = std::ranges::all_of(
        square.corners, [](const world::MapLand::Ground* at) { return at->shows >= 65536; });
    for (const world::CutWall& wall : cut.walls) {
        found.walls += wall.edge >= 0 ? 1 : 0;
        found.backs += wall.edge < 0 ? 1 : 0;
        if (wall.edge < 0 || !full) {
            continue;
        }
        // Where the beds show in full, a wall is as high as its bed says:
        // all of it, or as much of it as is over the hollow.
        const world::BedEdge& edge = cut.edges[static_cast<std::size_t>(wall.edge)];
        const std::int64_t scale = field.land->map().bed_scale;
        const auto whole = static_cast<std::int32_t>(((edge.lip - edge.foot) * scale) / 65536);
        const auto over = static_cast<std::int32_t>(((edge.lip - edge.roof) * scale) / 65536);
        for (std::size_t end = 0; end < 2; ++end) {
            const std::int32_t high = wall.high.at(end) - wall.low.at(end);
            found.walls_right =
                found.walls_right && (std::abs(high - whole) <= 64 || std::abs(high - over) <= 64);
        }
    }
}

// Whether a square of twice the size keeps the corners of its own parts
// where they are, when asked where they belong.
bool keeps_own(const CutField& field, std::int32_t i, std::int32_t j) {
    const world::LandSquare square = field.square(i, j);
    if (!world::may_be_cut(square, false)) {
        return true;
    }
    const world::CutSquare cut = world::cut_square(*field.land, square, false);
    world::SquareWalls walls(*field.land, square);
    bool kept = true;
    for (const world::CutPart& part : cut.parts) {
        for (const world::CutNode& node : part.nodes) {
            world::CutPlace found = walls.nearest(node.x, node.z, part.terrace);
            if (node.edge >= 0) {
                const world::BedEdge& edge = cut.edges[static_cast<std::size_t>(node.edge)];
                found = walls.nearest(node.x, node.z, edge, edge.above == part.terrace);
            }
            kept = kept && found.x == node.x && found.z == node.z && found.terrace == part.terrace;
        }
    }
    return kept;
}

// Whether two squares side by side, the one west of the other, say the same
// of where the corners of a smaller square belong that are on the side
// between them: and the same for the top and the foot of a wall. `down` is
// how far down that side the smaller square's north side is, and the corners
// are those on the smaller square's east side.
bool both_agree(world::SquareWalls& west, world::SquareWalls& east, std::int32_t far,
                const world::CutSquare& cut, std::int32_t across, std::int32_t down) {
    bool agree = true;
    for (const world::CutPart& part : cut.parts) {
        for (const world::CutNode& node : part.nodes) {
            if (node.x != across) {
                continue;
            }
            const world::CutPlace a = west.nearest(far, down + node.z, part.terrace);
            const world::CutPlace b = east.nearest(0, down + node.z, part.terrace);
            agree = agree && a.x == far && b.x == 0 && a.z == b.z && a.terrace == b.terrace;
            if (node.edge >= 0) {
                // On the line of a wall: its top and its foot belong at the
                // same place, which is on the same wall if the bigger square
                // has it.
                const world::BedEdge& edge = cut.edges[static_cast<std::size_t>(node.edge)];
                const world::CutPlace top = west.nearest(far, down + node.z, edge, true);
                const world::CutPlace foot = west.nearest(far, down + node.z, edge, false);
                agree = agree && top.x == foot.x && top.z == foot.z;
            }
        }
    }
    return agree;
}

// Whether the squares of a field of bigger blocks, asked where the corners
// of the smaller squares that lie along the sides between them belong, say
// the same from either side, and say the same for the top and the foot of a
// wall.
bool sides_agree(const CutField& fine, const CutField& coarse) {
    const auto walls_of = [&](std::int32_t k, std::int32_t l) -> std::optional<world::SquareWalls> {
        const world::LandSquare square = coarse.square(k, l);
        if (!world::may_be_cut(square, false)) {
            return std::nullopt;
        }
        return std::make_optional<world::SquareWalls>(*coarse.land, square);
    };
    bool agree = true;
    // Each smaller square on the west of a line between two bigger ones.
    for (std::int32_t i = 1; i < fine.across - 1; i += 2) {
        for (std::int32_t j = 0; j < fine.across; ++j) {
            const world::LandSquare square = fine.square(i, j);
            std::optional<world::SquareWalls> west = walls_of(i / 2, j / 2);
            std::optional<world::SquareWalls> east = walls_of((i / 2) + 1, j / 2);
            if (world::may_be_cut(square, false) && west && east) {
                agree = agree && both_agree(*west, *east, coarse.steps(),
                                            world::cut_square(*fine.land, square, false),
                                            fine.steps(), (j % 2) * fine.steps());
            }
        }
    }
    return agree;
}

// Up a hillside of a map to the highest wall on it.
world::Cell highest_wall(const world::MapLand& land) {
    const world::Cell corner = water(land.map(), 20, 30);
    const std::int32_t square = world::square_cells(land.map());
    std::int32_t highest = 0;
    world::Cell wall = corner;
    for (std::int32_t step = 0; step < 6000; ++step) {
        const world::Cell at(corner.x + (square / 2) - 3000 + step, 0,
                             corner.z + (square / 3) + (step / 3));
        const std::int32_t rise =
            std::abs(land.height(at.x + 1, at.z, 1) - land.height(at.x, at.z, 1));
        if (rise > highest) {
            highest = rise;
            wall = at;
        }
    }
    return wall;
}

void check_land_cut() {
    const world::MapLand bedded(steep_map(true));
    const world::Cell wall = highest_wall(bedded);
    constexpr std::int32_t kBlocks = 48;
    const world::Cell from((world::floor_divide(wall.x, 64) * 64) - 96, 0,
                           (world::floor_divide(wall.z, 64) * 64) - 96);
    const CutField field(bedded, from, kBlocks, 4);
    CutsFound found;
    bool sides_meet = true;
    for (std::int32_t i = 0; i < kBlocks; ++i) {
        for (std::int32_t j = 0; j < kBlocks; ++j) {
            look_at_cut(field, i, j, true, found);
            sides_meet = sides_meet &&
                         (i + 1 == kBlocks || along_side(field, i, j, Edge::East, true) ==
                                                  along_side(field, i + 1, j, Edge::West, true)) &&
                         (j + 1 == kBlocks || along_side(field, i, j, Edge::South, true) ==
                                                  along_side(field, i, j + 1, Edge::North, true));
        }
    }
    expect(found.cut > 40 && found.walls > 40,
           "round a wall of the beds there are squares of ground that are cut along it");
    expect(found.covered, "the parts of a cut square cover it once over");
    expect(sides_meet, "two squares side by side have the same ground, floors and roofs along "
                       "the side between them, cut or not");
    expect(found.walls_right, "the wall in a cut square is as high as its bed says");
    expect(found.lines_placed, "the line of an edge crosses the side of a square where the "
                               "smooth ground of the beds passes the edge's height");
    expect(found.lines_meet, "along the line of an edge the ground above is no lower than the "
                             "ground below, meets it where there is no wall, and has the ground "
                             "below for the floor of its hollow");
    expect(found.hollows > 10 && found.backs > 10 && found.hollows_right,
           "under the edge of a bed there is a hollow, with a floor, a roof over that, the "
           "ground over that, and a back");

    // The walls run along the same lines whatever size the blocks are.
    bool same_lines = true;
    for (std::int32_t at = 0; at < 6; ++at) {
        const world::Cell place((world::floor_divide(wall.x, 1024) * 1024) + (at * 1024), 0,
                                (world::floor_divide(wall.z, 1024) * 1024) - (at * 2048));
        const world::MapLand::Ground fine = bedded.ground(place.x, place.z, 4);
        for (const std::int32_t block : {16, 64, 256, 1024}) {
            const world::MapLand::Ground coarse = bedded.ground(place.x, place.z, block);
            same_lines = same_lines && coarse.beds && coarse.bed_smooth == fine.bed_smooth &&
                         coarse.terrace.great == fine.terrace.great;
        }
    }
    expect(same_lines, "what says where the walls of the beds run is the same in blocks of "
                       "every size");

    // Squares of twice the size, asked where the corners of the smaller
    // squares belong.
    const CutField coarse(bedded, from, kBlocks / 2, 8);
    bool own_kept = true;
    for (std::int32_t i = 0; i < kBlocks / 2; ++i) {
        for (std::int32_t j = 0; j < kBlocks / 2; ++j) {
            own_kept = own_kept && keeps_own(coarse, i, j);
        }
    }
    expect(own_kept, "a square asked where the corners of its own parts belong says where they "
                     "are");
    expect(sides_agree(field, coarse),
           "two squares side by side say the same of where a place on the side between them "
           "belongs, and the top and the foot of a wall belong at one place");
}

// What was found of a surface of ground.
struct FacesFound {
    std::size_t open = 0;
    std::size_t wrong_way = 0;
    std::size_t roofs = 0;
    std::size_t walls = 0;
};

// Looks at the surface of a stretch of a map's ground, `across` cells each
// way from the corner it is measured from: how many edges of its triangles
// have no opposite, but for those round the outside of the stretch; how
// many triangles do not have air in front of them and ground behind; and how
// many are roofs, facing down, and walls, upright.
FacesFound look_at_faces(const world::Land& land, const world::LandFaces& faces,
                         std::int32_t across) {
    using Key = std::array<std::int64_t, 6>;
    const auto key = [](Vec3 a, Vec3 b) {
        const auto part = [](float value) { return std::llround(value * 1024.0F); };
        return Key{part(a.x), part(a.y), part(a.z), part(b.x), part(b.y), part(b.z)};
    };
    const float far = static_cast<float>(across) * world::kCellSize;
    const auto outside = [far](Vec3 a, Vec3 b) {
        const auto both = [](float u, float v, float at) {
            return std::abs(u - at) < 1.0e-3F && std::abs(v - at) < 1.0e-3F;
        };
        return both(a.x, b.x, 0.0F) || both(a.x, b.x, far) || both(a.z, b.z, 0.0F) ||
               both(a.z, b.z, far);
    };
    const world::Position from = world::position_of(faces.from);
    std::map<Key, std::int32_t> edges;
    FacesFound found;
    for (const std::array<Vec3, 3>& triangle : faces.triangles) {
        for (std::size_t corner = 0; corner < 3; ++corner) {
            edges[key(triangle.at(corner), triangle.at((corner + 1) % 3))] += 1;
        }
        const Vec3 ab = triangle[1] - triangle[0];
        const Vec3 ac = triangle[2] - triangle[0];
        Vec3 out((ab.y * ac.z) - (ab.z * ac.y), (ab.z * ac.x) - (ab.x * ac.z),
                 (ab.x * ac.y) - (ab.y * ac.x));
        const float size = std::sqrt((out.x * out.x) + (out.y * out.y) + (out.z * out.z));
        // Slivers are left out: a step off one may be past the next face.
        if (size < 0.02F) {
            continue;
        }
        out = out * (1.0F / size);
        found.roofs += out.y < -0.5F ? 1 : 0;
        found.walls += std::abs(out.y) < 0.05F ? 1 : 0;
        const Vec3 middle = (triangle[0] + triangle[1] + triangle[2]) * (1.0F / 3.0F);
        const bool air_in_front =
            !world::in_ground(land, land.centre, world::moved(from, middle + (out * 0.03F)));
        const bool ground_behind =
            world::in_ground(land, land.centre, world::moved(from, middle - (out * 0.03F)));
        found.wrong_way += air_in_front && ground_behind ? 0 : 1;
    }
    for (const std::array<Vec3, 3>& triangle : faces.triangles) {
        for (std::size_t corner = 0; corner < 3; ++corner) {
            const Vec3 a = triangle.at(corner);
            const Vec3 b = triangle.at((corner + 1) % 3);
            if (!outside(a, b) && !edges.contains(key(b, a))) {
                found.open += 1;
            }
        }
    }
    return found;
}

// What is stood on of a map's land: its surface.
void check_stood_on() {
    const world::MapLand bedded(steep_map(true));
    const world::Cell wall = highest_wall(bedded);
    const world::Land land = {
        .centre = wall,
        .map = &bedded,
        .reach = 768,
        .block = 4,
        .levels = 11,
    };
    constexpr std::int32_t kAcross = 192;
    const world::Cell from((world::floor_divide(wall.x, 64) * 64) - 96, 0,
                           (world::floor_divide(wall.z, 64) * 64) - 96);
    const world::LandFaces faces = world::land_faces(land, from.x, from.z, kAcross, kAcross);
    const FacesFound found = look_at_faces(land, faces, kAcross);
    expect(faces.triangles.size() > std::size_t{4} * 48 * 48 && found.walls > 40,
           "the surface of a map's ground round a wall of the beds has the wall in it");
    expect(found.open == 0, "the surface of a map's ground has no gaps in it: every edge of a "
                            "triangle has its opposite");
    expect(found.wrong_way == 0, "every triangle of the surface has air in front of it and "
                                 "ground behind it");
    expect(found.roofs > 10, "under the edge of a bed the surface goes in: there are roofs");

    // The top of the ground over a place is where the surface is.
    bool tops_right = true;
    const world::Position corner = world::position_of(faces.from);
    for (std::size_t at = 0; at < faces.triangles.size(); at += 7) {
        const std::array<Vec3, 3>& triangle = faces.triangles[at];
        const Vec3 ab = triangle[1] - triangle[0];
        const Vec3 ac = triangle[2] - triangle[0];
        // Only what lies flat enough to be over a place: not walls, whose
        // middles are on the line between two parts of the ground.
        if (std::abs((ab.z * ac.x) - (ab.x * ac.z)) < 0.05F) {
            continue;
        }
        const Vec3 middle = (triangle[0] + triangle[1] + triangle[2]) * (1.0F / 3.0F);
        const float above_sea =
            static_cast<float>(world::land_top(land, world::moved(corner, middle))) /
            static_cast<float>(world::kStepsPerMetre);
        const float top = above_sea - (static_cast<float>(faces.from.y) * world::kCellSize);
        tops_right = tops_right && top >= middle.y - 0.02F;
    }
    expect(tops_right, "the top of the ground over a place is no lower than any of the surface "
                       "there");
    const world::Land made_up = {
        .centre = world::Cell(0, 0, 0),
        .map = nullptr,
        .reach = 768,
        .block = 4,
        .levels = 11,
    };
    expect(world::land_faces(made_up, 0, 0, 32, 32).triangles.empty() &&
               !world::land_ground(made_up, 0, 0, 32, 32).empty(),
           "the made-up land is stood on by its pieces and has no surface");
}

void check_map_level() {
    const world::MapLand hills(hilly_map());
    const world::Map& map = hills.map();
    const world::Land land = {
        .centre = world::Cell(0, 0, 0),
        .map = &hills,
        .reach = 192,
        .block = 4,
        .levels = 13,
    };
    const world::Cell sea = water(map, kSeaColumn, 5);
    const world::Cell sea_block(world::floor_divide(sea.x, 4) * 4, 0,
                                world::floor_divide(sea.z, 4) * 4);
    const world::Column under = world::land_column(land, sea_block.x, sea_block.z, 4);
    expect(under.layers.size() == 1 && under.layers.front().surface == world::Surface::Water &&
               std::ranges::all_of(under.layers.front().tops,
                                   [](std::int32_t top) { return top == 0; }),
           "where a map is under the sea the ground is water, level with the sea");
    const world::Cell hill = water(map, kSeaColumn + 1, 5);
    const world::Cell hill_block(world::floor_divide(hill.x, 32) * 32, 0,
                                 world::floor_divide(hill.z, 32) * 32);
    expect(world::land_column(land, hill_block.x, hill_block.z, 4).layers.front().surface ==
               world::Surface::Grass,
           "low ground on a map is grass");

    const world::Dungeon level = world::mapped_land(hills, hill_block, 768, 4, 11);
    const world::Land mapped = level.land.value_or(world::Land{});
    expect(mapped.map == &hills && level.pieces.empty(),
           "a level in the land of a map has that land and no pieces of its own");
    expect(world::in_ground(mapped, hill_block, world::moved(level.start, {0.0F, -1.0F, 0.0F})) &&
               !world::in_ground(mapped, hill_block, world::moved(level.start, {0.0F, 1.0F, 0.0F})),
           "a level in the land of a map starts on its ground");
    const world::LandFaces faces = world::land_faces(mapped, hill_block.x, hill_block.z,
                                                     world::kChunkCells, world::kChunkCells);
    const std::size_t blocks = world::kChunkCells / 4;
    expect(world::land_ground(mapped, hill_block.x, hill_block.z, world::kChunkCells,
                              world::kChunkCells)
                   .empty() &&
               faces.triangles.size() >= 4 * blocks * blocks,
           "a chunk of a map's ground is no pieces but a surface, of four triangles or more for "
           "each block");
}

} // namespace

int main() {
    try {
        check_sector_ids();
        check_normalizing();
        check_cells_and_distances();
        check_pieces();
        check_turned();
        check_ground();
        check_land();
        check_land_ground();
        check_spaces();
        check_dungeon();
        check_map();
        check_map_valleys();
        check_map_ground();
        check_beds();
        check_map_beds();
        check_terraces();
        check_land_cut();
        check_stood_on();
        check_map_level();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-worldcheck: %s\n", error.what());
        return 1;
    }
    std::printf("ersatsz-worldcheck: %d of %d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
