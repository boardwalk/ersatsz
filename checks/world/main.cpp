// Checks the arithmetic of world coordinates, the pieces placed on the grid
// and the spaces between them: the parts with exact answers that everything
// else leans on.

#include "common/check.h"
#include "dungeon/first.h"
#include "dungeon/generator.h"
#include "dungeon/plan.h"
#include "dungeon/room_designs.h"
#include "land/beds.h"
#include "land/cut.h"
#include "land/land.h"
#include "land/map.h"
#include "land/map_land.h"
#include "land/walk.h"
#include "places/encoding.h"
#include "places/places.h"
#include "places/rooms.h"
#include "places/site.h"
#include "places/spots.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/text.h"
#include "record/value.h"
#include "world/level.h"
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
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using world::Cell;
using world::Position;
using world::Sector;
using world::Vec3;

// What can be checked while compiling is.
static_assert(world::divide_down(255, 256) == 0);
static_assert(world::divide_down(256, 256) == 1);
static_assert(world::divide_down(-1, 256) == -1);
static_assert(world::divide_down(-256, 256) == -1);
static_assert(world::divide_down(-257, 256) == -2);
static_assert(world::get_sector(Cell(0, 0, 0)) == Sector(0, 0, 0));
static_assert(world::get_sector(Cell(-1, 511, 512)) == Sector(-1, 0, 1));
static_assert(world::get_first_cell(Sector(-1, 0, 1)) == Cell(-512, 0, 512));
static_assert(world::get_chunk(Cell(-1, 31, 32)) == Cell(-32, 0, 32));
// A sector is a whole number of chunks, and a chunk a whole number of metres.
static_assert(world::kSectorCells % world::kChunkCells == 0);
static_assert(world::kChunkCells % world::kCellsPerMetre == 0);
// The home sector is the middle value on every axis: the top bit of each 21.
static_assert(world::make_sector_id(Sector(0, 0, 0)).value ==
              ((1ULL << 20U) | (1ULL << 41U) | (1ULL << 62U)));
static_assert(world::make_sector_id(Sector(-world::kSectorReach, -world::kSectorReach,
                                           -world::kSectorReach))
                  .value == 0);
static_assert(world::has_id(Sector(world::kSectorReach - 1, 0, -world::kSectorReach)));
static_assert(!world::has_id(Sector(world::kSectorReach, 0, 0)));
static_assert(world::wrap(0) == 0 && world::wrap(5) == 5 && world::wrap(-5) == -5);
static_assert(world::wrap(world::kWorldSectors / 2) == -world::kWorldSectors / 2);
static_assert(world::wrap((world::kWorldSectors / 2) - 1) == (world::kWorldSectors / 2) - 1);
static_assert(world::wrap(world::kWorldSectors + 7) == 7);
static_assert(world::wrap(-world::kWorldSectors - 7) == -7);

using check::expect;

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
        const world::SectorId id = world::make_sector_id(sector);
        expect(world::get_sector(id) == sector, "a sector comes back from its id");
        expect(id.value < (1ULL << 63U), "an id uses 63 bits");
        seen.insert(id.value);
    }
    expect(seen.size() == sectors.size(), "different sectors have different ids");
    expect(world::make_sector_id(Sector(0, 0, 0)).value == 0x4000'0200'0010'0000ULL,
           "the home sector is the middle value on each axis");
}

void check_normalizing() {
    const auto size = static_cast<float>(world::kSectorSize);

    expect(same(world::normalize({.sector = {3, 4, 5}, .offset = {1.5F, 0.0F, 255.5F}}),
                {.sector = {3, 4, 5}, .offset = {1.5F, 0.0F, 255.5F}}),
           "a normalized position is left alone");
    expect(same(world::normalize({.sector = {0, 0, 0}, .offset = {size, 2.0F * size, 700.25F}}),
                {.sector = {1, 2, 2}, .offset = {0.0F, 0.0F, 188.25F}}),
           "offsets past the far side carry into the sector");
    expect(same(world::normalize({.sector = {0, 0, 0}, .offset = {-0.25F, -size, -300.0F}}),
                {.sector = {-1, -1, -2}, .offset = {255.75F, 0.0F, 212.0F}}),
           "offsets below zero borrow from the sector");

    // A hair below a sector's floor cannot be told from the floor once it is
    // measured from the sector underneath, so it lands on the floor.
    const Position hair = world::normalize({.sector = {7, 0, 0}, .offset = {-1.0e-9F, 0.0F, 0.0F}});
    expect(same(hair, {.sector = {7, 0, 0}, .offset = {0.0F, 0.0F, 0.0F}}),
           "a hair below a floor rounds on to the floor, in the same sector");

    // The largest float below 256 stays where it is.
    const float below = std::nextafter(size, 0.0F);
    expect(same(world::normalize({.sector = {0, 0, 0}, .offset = {below, below, below}}),
                {.sector = {0, 0, 0}, .offset = {below, below, below}}),
           "the last float in a sector stays in it");
}

void check_cells_and_distances() {
    // Cells are half a metre: this one is 996 m east, 3 m down and 412 m north.
    const Cell cell(1992, -6, -824);
    const Position corner = world::make_position(cell);
    expect(same(corner, {.sector = {3, -1, -2}, .offset = {228.0F, 253.0F, 100.0F}}),
           "a cell's corner, as sector and offset");
    expect(world::get_cell(corner) == cell, "a corner is in its own cell");
    expect(world::get_cell(world::make_position(cell, {0.999F, 0.5F, 0.0F})) == cell,
           "a point inside a cell is in that cell");
    expect(world::get_cell(world::make_position(cell, {1.0F, 1.0F, 1.0F})) == cell + Cell(1, 1, 1),
           "the far corner belongs to the next cell");
    expect(same(world::make_position(cell + Cell(1, 1, 1)).offset, {228.5F, 253.5F, 100.5F}),
           "the next cell is half a metre on");
    expect(same(world::convert_to_metres(Cell(3, -4, 512)), {1.5F, -2.0F, 256.0F}),
           "cells as metres");

    // Across a sector line the distance is exact, because the sectors are
    // subtracted as whole numbers first.
    const Position west = {.sector = {3, 0, 0}, .offset = {255.5F, 10.0F, 20.0F}};
    const Position east = {.sector = {4, 0, 0}, .offset = {0.25F, 10.0F, 20.0F}};
    expect(same(world::get_offset(west, east), {0.75F, 0.0F, 0.0F}), "a step across a sector line");
    expect(same(world::add_offset(west, {0.75F, 0.0F, 0.0F}), east), "moving across a sector line");
    expect(same(world::add_offset(east, {-0.75F, 0.0F, 0.0F}), west), "and back");

    // The same holds as far from home as there is as in the middle.
    const std::int32_t half = world::kWorldSectors / 2;
    const Sector far(half - 2, -world::kSectorReach, half - 1);
    const Position a = {.sector = far, .offset = {255.5F, 0.125F, 3.0F}};
    const Position b = world::add_offset(a, {1.0F, -0.25F, 0.5F});
    expect(same(b, {.sector = {far.x + 1, far.y - 1, far.z}, .offset = {0.5F, 255.875F, 3.5F}}),
           "moving across sector lines far from home");
    expect(same(world::get_offset(a, b), {1.0F, -0.25F, 0.5F}), "and measuring it");

    // The world goes round, east to west and south to north, and not up and
    // down.
    const Position east_end = {.sector = {half - 1, 9, 0}, .offset = {255.5F, 1.0F, 2.0F}};
    const Position west_end = {.sector = {-half, 9, 0}, .offset = {0.25F, 1.0F, 2.0F}};
    expect(same(world::add_offset(east_end, {0.75F, 0.0F, 0.0F}), west_end),
           "a step east from the furthest east is the furthest west");
    expect(same(world::add_offset(west_end, {-0.75F, 0.0F, 0.0F}), east_end), "and back");
    expect(same(world::get_offset(east_end, west_end), {0.75F, 0.0F, 0.0F}) &&
               same(world::get_offset(west_end, east_end), {-0.75F, 0.0F, 0.0F}),
           "the way between them is the short way round");
    const Position south_end = {.sector = {0, 0, half - 1}, .offset = {0.0F, 0.0F, 255.0F}};
    expect(same(world::add_offset(south_end, {0.0F, 0.0F, 2.0F}),
                {.sector = {0, 0, -half}, .offset = {0.0F, 0.0F, 1.0F}}),
           "a step south from the furthest south is the furthest north");
    expect(same(world::normalize({.sector = {0, half, 0}, .offset = {}}),
                {.sector = {0, half, 0}, .offset = {}}),
           "up and down the world does not go round");
    // A cell counted the long way round is the same place.
    const Cell round(world::kWorldSectors * world::kSectorCells, 0, 0);
    expect(same(world::make_position(cell + round), corner) &&
               same(world::make_position(cell - round), corner),
           "a cell once more round the world is the same place");
    expect(same(world::get_offset(world::make_position(Cell(-3, 0, 0) + round),
                                  world::make_position(Cell(5, 0, 0))),
                {4.0F, 0.0F, 0.0F}),
           "and distances from it are the same");
}

void check_pieces() {
    const world::Piece box =
        world::make_grid_piece(world::Shape::Box, {.low = {10, 0, -6}, .size = {4, 2, 3}});
    expect(world::get_corners(box).size() == 8, "a box has eight corners");
    expect(world::get_top_height(box, 0.0F, 0.0F) == 1.0F &&
               world::get_top_height(box, 2.0F, 1.5F) == 1.0F,
           "a box is as high as its space all over");

    // A ramp 4 m long and 2 m high, highest on each side in turn.
    world::Piece ramp =
        world::make_grid_piece(world::Shape::Ramp, {.low = {0, 0, 0}, .size = {8, 4, 8}});
    expect(world::get_corners(ramp).size() == 6, "a ramp has six corners");
    expect(world::get_top_height(ramp, 0.0F, 1.0F) == 0.0F &&
               world::get_top_height(ramp, 1.0F, 1.0F) == 0.5F &&
               world::get_top_height(ramp, 4.0F, 3.0F) == 2.0F,
           "a ramp that is highest on the east rises to the east");
    ramp.high_side = world::Side::West;
    expect(world::get_top_height(ramp, 0.0F, 1.0F) == 2.0F &&
               world::get_top_height(ramp, 4.0F, 1.0F) == 0.0F,
           "and one highest on the west, to the west");
    ramp.high_side = world::Side::South;
    expect(world::get_top_height(ramp, 1.0F, 0.0F) == 0.0F &&
               world::get_top_height(ramp, 1.0F, 3.0F) == 1.5F,
           "south");
    ramp.high_side = world::Side::North;
    expect(world::get_top_height(ramp, 1.0F, 0.0F) == 2.0F &&
               world::get_top_height(ramp, 1.0F, 4.0F) == 0.0F,
           "north");
    expect(world::get_corners(ramp).size() == 6, "whichever way it faces");

    // Pieces that only touch do not overlap; pieces that share a cell do.
    const world::Piece beside =
        world::make_grid_piece(world::Shape::Box, {.low = {14, 0, -6}, .size = {1, 1, 1}});
    const world::Piece inside =
        world::make_grid_piece(world::Shape::Box, {.low = {13, 1, -4}, .size = {5, 5, 5}});
    expect(!world::is_overlapping(box, beside) && !world::is_overlapping(beside, box),
           "touching is not overlap");
    expect(world::is_overlapping(box, inside) && world::is_overlapping(inside, box),
           "sharing a cell is");

    const auto chunks = world::split_by_chunk({box, beside, inside, ramp});
    expect(chunks.size() == 2 && chunks.at(Cell(0, 0, -32)).size() == 3 &&
               chunks.at(Cell(0, 0, 0)).size() == 1,
           "pieces are grouped by the chunk their lowest corner is in");
}

// Pieces that are turned, and put where no grid has a place.
void check_turned() {
    using world::Vec3;
    // A quarter turn about the upright takes east to north, exactly, and
    // turning back undoes it.
    const world::Rotation quarter = {.x = 0, .y = 1, .z = 0, .w = 1};
    expect(world::rotate(quarter, {1.0F, 2.0F, 3.0F}) == Vec3(3.0F, 2.0F, -1.0F) &&
               world::rotate_back(quarter, {3.0F, 2.0F, -1.0F}) == Vec3(1.0F, 2.0F, 3.0F),
           "a quarter turn is exact, and turning back undoes it");
    expect(world::rotate({}, {0.3F, -7.25F, 11.0F}) == Vec3(0.3F, -7.25F, 11.0F),
           "no turn leaves a point where it is");
    // Any turn keeps lengths, and the same numbers twice as big are the
    // same turn.
    const world::Rotation odd = {.x = 2, .y = 1, .z = 3, .w = 7};
    const Vec3 point(1.5F, -2.0F, 0.75F);
    const Vec3 moved = world::rotate(odd, point);
    const Vec3 again = world::rotate({.x = 4, .y = 2, .z = 6, .w = 14}, point);
    const auto length = [](Vec3 v) { return std::sqrt((v.x * v.x) + (v.y * v.y) + (v.z * v.z)); };
    const Vec3 back = world::rotate_back(odd, moved) - point;
    expect(std::abs(length(moved) - length(point)) < 1.0e-5F && same(moved, again) &&
               length(back) < 1.0e-5F,
           "a turn keeps lengths, and goes by which way its numbers point, not how big they are");

    // A box 4 m by 1 m by 2 m, a quarter turned, half a metre off any cell's
    // corner each way: it lies north of where it is put, not east.
    world::Piece slab =
        world::make_grid_piece(world::Shape::Box, {.low = {10, 4, 10}, .size = {8, 2, 4}});
    slab.position = world::add_offset(slab.position, {0.25F, 0.125F, 0.25F});
    slab.rotation = quarter;
    const world::Bounds bounds = world::get_bounds(slab);
    expect(same(world::get_offset(slab.position, bounds.low), {0.0F, 0.0F, -4.0F}) &&
               same(bounds.size, {2.0F, 1.0F, 4.0F}),
           "the bounds of a turned piece are those of its shape, turned");
    const auto at = [&slab](float east, float up, float south) {
        return world::add_offset(slab.position, {east, up, south});
    };
    expect(world::is_inside(slab, at(1.0F, 0.5F, -3.0F)) &&
               !world::is_inside(slab, at(3.0F, 0.5F, 1.0F)),
           "and what is inside it is what is inside its shape, turned");
    // A ramp that rises to its own east rises to the north once it is turned.
    world::Piece ramp = slab;
    ramp.shape = world::Shape::Ramp;
    expect(world::is_inside(ramp, at(1.0F, 0.7F, -3.5F)) &&
               !world::is_inside(ramp, at(1.0F, 0.7F, -0.5F)),
           "a turned ramp rises the way it is turned to");
    // The faces of any piece close it: turned, they enclose what its shape
    // holds. Each face stands for a cone from the piece's corner.
    for (const world::Piece& piece : {slab, ramp}) {
        float six_times_volume = 0.0F;
        for (const world::Face& face : world::get_faces(piece)) {
            for (std::size_t i = 1; i + 1 < face.corners.size(); ++i) {
                const Vec3 a = world::rotate(piece.rotation, face.corners[0]);
                const Vec3 b = world::rotate(piece.rotation, face.corners[i]);
                const Vec3 c = world::rotate(piece.rotation, face.corners[i + 1]);
                const Vec3 out = world::rotate(piece.rotation, face.normal);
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
        world::make_grid_piece(world::Shape::Box, {.low = {11, 4, 11}, .size = {2, 2, 2}});
    expect(!world::is_overlapping(slab, beside) &&
               world::split_by_chunk({slab}).contains(Cell(0, 0, 0)),
           "a turned piece is where its bounds are");
}

// How many of a level's pieces a point is inside.
std::ptrdiff_t solid_at(const world::Level& level, const world::Position& point) {
    return std::ranges::count_if(level.pieces, [&point](const world::Piece& piece) {
        const world::Vec3 at =
            world::rotate_back(piece.rotation, world::get_offset(piece.position, point));
        const world::Vec3 size = piece.size;
        return at.x > 0.0F && at.x < size.x && at.z > 0.0F && at.z < size.z && at.y > 0.0F &&
               at.y < world::get_top_height(piece, at.x, at.z);
    });
}

void check_ground() {
    // A block of ground 2 m square in a space 2 m high. Its corners are at
    // 0.5 m, 1 m, 1 m and 2 m: north-west, north-east, south-west, south-east.
    const world::Piece block = world::make_ground_piece(
        {.low = {0, 0, 0}, .size = {4, 4, 4}}, {128, 256, 256, 512}, world::Surface::Stone);
    // Steps are whole parts of a metre that a float holds exactly, so these
    // heights are exact.
    const auto near = [](float height, float expected) { return height == expected; };
    expect(near(world::get_top_height(block, 0.0F, 0.0F), 0.5F) &&
               near(world::get_top_height(block, 2.0F, 0.0F), 1.0F) &&
               near(world::get_top_height(block, 0.0F, 2.0F), 1.0F) &&
               near(world::get_top_height(block, 2.0F, 2.0F), 2.0F),
           "ground is as high at each corner as it says");
    expect(near(world::get_top_height(block, 1.0F, 0.0F), 0.75F) &&
               near(world::get_top_height(block, 2.0F, 1.0F), 1.5F),
           "and runs straight along each edge between them");
    // The corners here make a ridge from north-west to south-east, so the
    // middle is half way between those two, above the other two.
    expect(near(world::get_top_height(block, 1.0F, 1.0F), 1.25F), "the middle is on the ridge");
    expect(world::get_corners(block).size() == 8, "its shape has a corner for each of its own");
    world::Piece wedge = block;
    wedge.corner_heights = {0.0F, 1.0F, 0.0F, 1.0F};
    expect(world::get_corners(wedge).size() == 6, "less the ones that are down at the bottom");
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
            const std::int32_t here = land::get_trial_height(centre, x, z, 1);
            gentle = gentle && std::abs(land::get_trial_height(centre, x + 1, z, 1) - here) < 128 &&
                     std::abs(land::get_trial_height(centre, x, z + 1, 1) - here) < 128;
            same_round =
                same_round && land::get_trial_height(centre, x + round, z - round, 1) == here;
        }
    }
    expect(gentle, "the land has no step as high as a cell between neighbouring corners");
    expect(same_round, "the land is the same again once round the world");
    const world::Level land = land::make_trial_level(centre, 32, 4, 1);
    std::map<std::array<std::int32_t, 2>, std::set<std::int32_t>> tops;
    for (const world::Piece& piece : land.pieces) {
        // West of the cave, where nothing is hollowed out of the ground.
        // Blocks of ground are built on the grid: in cells and steps they are
        // whole numbers.
        const Cell low = world::get_cell(piece.position);
        const auto across = static_cast<std::int32_t>(std::lround(piece.size.x / world::kCellSize));
        if (piece.shape != world::Shape::Ground || low.x + across > centre.x + 16) {
            continue;
        }
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::int32_t x = low.x + (corner % 2 == 0 ? 0 : across);
            const std::int32_t z = low.z + (corner < 2 ? 0 : across);
            tops[{x, z}].insert(
                (low.y * world::kStepsPerCell) +
                static_cast<std::int32_t>(std::lround(piece.corner_heights.at(corner) *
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
            const land::LandLevel here = land::get_level_area(land, size, round);
            const land::LandLevel next = land::get_level_area(land, size + 1, round);
            const std::int32_t step = land::kLevelStep * here.block_size;
            const std::int32_t reach = (here.block_count * here.block_size) / 2;
            on_corners = on_corners &&
                         world::divide_down(here.x, next.block_size) * next.block_size == here.x &&
                         world::divide_down(here.z, next.block_size) * next.block_size == here.z;
            round_it = round_it && round.x - (here.x + reach) >= 0 &&
                       round.x - (here.x + reach) < step && round.z - (here.z + reach) >= 0 &&
                       round.z - (here.z + reach) < step;
            const land::LandLevel moved =
                land::get_level_area(land, size, round + Cell(step, 0, -step));
            steps = steps && moved.x == here.x + step && moved.z == here.z - step;
        }
    }
    // A land drawn in several sizes of block reaches a whole number of the
    // steps it moves by, and four at least, whatever it was asked to reach:
    // with fewer, a size could end beyond where the next has begun to turn
    // into its far form.
    const std::int32_t step = land::kLevelStep * 4;
    expect(land::make_trial_level(centre, 768, 4, 11).land.value_or(world::Land{}).reach == 768 &&
               land::make_trial_level(centre, 700, 4, 11).land.value_or(world::Land{}).reach ==
                   768 &&
               land::make_trial_level(centre, 10, 4, 11).land.value_or(world::Land{}).reach ==
                   4 * step &&
               land::make_trial_level(centre, 768, 8, 11).land.value_or(world::Land{}).reach ==
                   8 * step &&
               land::make_trial_level(centre, 100, 4, 1).land.value_or(world::Land{}).reach == 100,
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
        const world::Level wide = land::make_trial_level(centre, 768, size, 11);
        const world::Land land = wide.land.value_or(world::Land{});
        const world::Box cave = wide.spaces.at(0).boxes.at(0);
        // The ground round the cave, made as it would be for standing on.
        world::Level level;
        level.pieces = land::make_ground_pieces(land, cave.low.x - 16, cave.low.z - 16,
                                                cave.size.x + 32, cave.size.z + 32);
        const world::Vec3 extent = world::convert_to_metres(cave.size);
        // Near its far end, and off the lines where blocks meet.
        const world::Position inside =
            world::add_offset(world::make_position(cave.low),
                              {extent.x - 3.3F, extent.y * 0.5F, (extent.z * 0.5F) + 0.3F});
        const world::Position over = world::add_offset(inside, {0.0F, extent.y, 0.0F});
        expect(solid_at(level, inside) == 0 && solid_at(level, over) == 1,
               "the cave is hollow under the mound, in blocks of any size");
        // At points all through the cave and the ground round it: every
        // metre and a half across, every half metre up.
        bool same_answer = true;
        for (std::int32_t i = 0; i < 24; ++i) {
            for (std::int32_t j = 0; j < 10; ++j) {
                for (std::int32_t k = 0; k < 32; ++k) {
                    const world::Position point = world::add_offset(
                        world::make_position(cave.low), {(static_cast<float>(i) * 1.5F) - 4.25F,
                                                         (static_cast<float>(k) * 0.5F) - 2.25F,
                                                         (static_cast<float>(j) * 1.5F) - 5.25F});
                    same_answer = same_answer && land::is_in_ground(land, centre, point) ==
                                                     (solid_at(level, point) > 0);
                }
            }
        }
        expect(same_answer, "the land and its pieces agree on what is in the ground");
    }

    // Far off, the ground is what is drawn there, in bigger blocks.
    const world::Level wide = land::make_trial_level(centre, 768, 4, 11);
    const world::Land land = wide.land.value_or(world::Land{});
    const land::LandLevel far = land::get_level_area(land, 9, centre);
    const Cell corner(far.x + far.block_size, 0, far.z + (5 * far.block_size));
    const float top =
        static_cast<float>(land::get_trial_height(centre, corner.x, corner.z, far.block_size)) /
        static_cast<float>(world::kStepsPerMetre);
    const world::Position at_top =
        world::add_offset(world::make_position(corner), {0.5F, top, 0.5F});
    expect(land::is_in_ground(land, centre, world::add_offset(at_top, {0.0F, -3.0F, 0.0F})) &&
               !land::is_in_ground(land, centre, world::add_offset(at_top, {0.0F, 3.0F, 0.0F})),
           "far off, the ground is as high as the big blocks drawn there are");
    // A big block on a mountainside, whose corners are hundreds of metres
    // apart in height: just under its highest corner is in the ground.
    const land::LandLevel steep = land::get_level_area(land, 10, centre);
    bool found = false;
    bool right = true;
    for (std::int32_t i = 0; i < steep.block_count && !found; ++i) {
        const Cell at(steep.x + (i * steep.block_size), 0, steep.z);
        const land::Column column = land::make_trial_column(centre, at.x, at.z, steep.block_size);
        const std::array<std::int32_t, 4>& tops = column.layers.front().tops;
        const auto [lowest, highest] = std::ranges::minmax(tops);
        if (highest - lowest < 300 * world::kStepsPerMetre) {
            continue;
        }
        found = true;
        const auto high = static_cast<std::int32_t>(std::ranges::max_element(tops) - tops.begin());
        // Ten metres in from that corner, where the top is still within
        // twenty of it.
        const float across = static_cast<float>(steep.block_size) * world::kCellSize;
        const world::Position under = world::add_offset(
            world::make_position(at),
            {high % 2 == 0 ? 10.0F : across - 10.0F,
             static_cast<float>(highest) / static_cast<float>(world::kStepsPerMetre),
             high < 2 ? 10.0F : across - 10.0F});
        right = land::is_in_ground(land, centre, world::add_offset(under, {0.0F, -30.0F, 0.0F})) &&
                !land::is_in_ground(land, centre, world::add_offset(under, {0.0F, 30.0F, 0.0F}));
    }
    expect(found && right, "a point under the high corner of a steep, big block is in the ground");
    const land::LandLevel last = land::get_level_area(land, 12, centre);
    expect(!land::is_in_ground(land, centre,
                               world::make_position({last.x - 100, -100'000, last.z - 100})),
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
        return world::add_offset(world::make_position(Cell(10, 0, 10)), {x, y, z});
    };
    expect(world::is_inside(space, at(3.5F, 1.0F, 1.5F)) &&
               world::is_inside(space, at(1.0F, 1.0F, 7.5F)),
           "a point in either box of a space is inside it");
    expect(!world::is_inside(space, at(3.5F, 1.0F, 2.5F)) &&
               !world::is_inside(space, at(1.0F, 3.5F, 1.0F)),
           "a point in the corner the boxes leave, or above them, is not");
    expect(world::is_inside(space, at(4.0F, 3.0F, 2.0F)), "the faces of a box count as inside");
    expect(!world::is_inside(space, at(4.25F, 1.0F, 1.0F)) &&
               world::is_inside(space, at(4.25F, 1.0F, 1.0F), 0.5F) &&
               !world::is_inside(space, at(4.75F, 1.0F, 1.0F), 0.5F),
           "a margin reaches that far out and no further");
}

void check_dungeon() {
    // The same dungeon in two places is the same pieces, moved.
    const Cell shift = world::get_first_cell(Sector(60'000, -5, -40'000));
    const world::Level here = dungeon::make_first_dungeon(dungeon::kFirstDungeonBase);
    const world::Level there = dungeon::make_first_dungeon(dungeon::kFirstDungeonBase + shift);
    bool same_pieces = here.pieces.size() == there.pieces.size();
    for (std::size_t i = 0; same_pieces && i < here.pieces.size(); ++i) {
        const world::Piece& a = here.pieces.at(i);
        const world::Piece& b = there.pieces.at(i);
        same_pieces = a.shape == b.shape && a.surface == b.surface && a.high_side == b.high_side &&
                      a.size == b.size && a.rotation == b.rotation &&
                      world::get_cell(a.position) + shift == world::get_cell(b.position) &&
                      same(a.position.offset, b.position.offset);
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
            overlaps += world::is_overlapping(here.pieces.at(i), here.pieces.at(j)) ? 1 : 0;
        }
    }
    expect(sized, "every piece has a size");
    expect(overlaps == 0, "no two pieces overlap");

    // It is where it was meant to be: across a sector line and across sea level.
    std::set<Sector> sectors;
    for (const world::Piece& piece : here.pieces) {
        // Its lowest corner, and just inside its highest.
        const world::Bounds bounds = world::get_bounds(piece);
        sectors.insert(bounds.low.sector);
        sectors.insert(
            world::add_offset(bounds.low, bounds.size - world::Vec3(0.25F, 0.25F, 0.25F)).sector);
    }
    expect(sectors.contains(Sector(3, 0, -2)) && sectors.contains(Sector(4, 0, -2)) &&
               sectors.contains(Sector(3, -1, -2)) && sectors.contains(Sector(4, -1, -2)),
           "the first dungeon spans four sectors");

    // Its spaces: the start is out on the field, in none of them, and every
    // place on the circuit below the field is in one.
    const auto spaces_at = [&here](const world::Position& feet) {
        const world::Position middle = world::add_offset(feet, {0.0F, 0.8F, 0.0F});
        return std::ranges::count_if(here.spaces, [&middle](const world::Space& space) {
            return world::is_inside(space, middle);
        });
    };
    expect(spaces_at(here.start) == 0, "the start is outside every space");
    expect(here.spaces.size() == 9 && here.open_space_count == 2 &&
               !world::is_open_to_sky(here, 6) && world::is_open_to_sky(here, 7) &&
               world::is_open_to_sky(here, 8),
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
            const world::Vec3 size = world::convert_to_metres(box.size);
            const world::Position top = world::add_offset(
                world::make_position(box.low), {size.x * 0.5F, size.y - 0.25F, size.z * 0.5F});
            hollow = hollow && solid_at(here, top) == 0;
        }
    }
    expect(hollow, "the top of every box of every space is empty");
}

// Whether a walk takes every way of a plan, each step from where the last
// came to and none of them up a drop, on from the goal or through a door
// whose key has not been come to yet, from the start to the goal.
bool walks_all(const dungeon::Plan& plan, const std::vector<dungeon::Step>& walk) {
    std::vector<bool> walked(plan.passages.size(), false);
    std::vector<bool> held(plan.keys.size(), false);
    std::size_t at = dungeon::kStartRoom;
    const auto pick_up = [&] {
        for (std::size_t key = 0; key < plan.keys.size(); ++key) {
            held.at(key) = held.at(key) || plan.keys.at(key) == at;
        }
    };
    pick_up();
    bool good = true;
    for (const dungeon::Step step : walk) {
        const dungeon::Passage& way = plan.passages.at(step.passage);
        good = good && dungeon::get_room_before(plan, step) == at && at != dungeon::kGoalRoom &&
               (step.forwards || way.kind == dungeon::PassageKind::Open) &&
               (way.lock == dungeon::kNoLock || held.at(way.lock));
        walked.at(step.passage) = true;
        at = dungeon::get_room_after(plan, step);
        pick_up();
    }
    return good && at == dungeon::kGoalRoom &&
           std::ranges::all_of(walked, [](bool was) { return was; });
}

void check_plans() {
    using dungeon::PassageKind;
    expect(dungeon::is_solvable(dungeon::make_smallest_plan()), "the smallest plan is sound");
    dungeon::Plan drop_in = dungeon::make_smallest_plan();
    drop_in.passages.front().kind = PassageKind::Drop;
    expect(dungeon::is_solvable(drop_in) && walks_all(drop_in, dungeon::find_tour(drop_in)),
           "and so is one whose only way is a drop, since nobody has to come back");
    // A room between the start and the goal that can only be dropped out
    // of, towards the start.
    dungeon::Plan no_way_there = dungeon::make_smallest_plan();
    no_way_there.rooms.push_back(dungeon::RoomKind::Plain);
    no_way_there.passages = {
        {.from = 2, .to = dungeon::kStartRoom, .kind = PassageKind::Drop},
        {.from = 2, .to = dungeon::kGoalRoom, .kind = PassageKind::Open},
    };
    expect(!dungeon::is_solvable(no_way_there) && dungeon::find_tour(no_way_there).empty(),
           "a plan whose goal cannot be reached is not sound");
    // A room that can be dropped into, and not left.
    dungeon::Plan pit = dungeon::make_smallest_plan();
    pit.rooms.push_back(dungeon::RoomKind::Plain);
    pit.passages.push_back({.from = dungeon::kStartRoom, .to = 2, .kind = PassageKind::Drop});
    expect(!dungeon::is_solvable(pit), "nor one with a room the goal cannot be reached from");
    dungeon::Plan beyond = dungeon::make_smallest_plan();
    beyond.rooms.push_back(dungeon::RoomKind::Plain);
    beyond.passages.push_back({.from = dungeon::kGoalRoom, .to = 2, .kind = PassageKind::Open});
    expect(!dungeon::is_solvable(beyond), "nor one with a way on from the goal");

    // A room past a drop, with a locked door the only way on from it. With
    // the key in that room nobody can be stuck there. With the key up at
    // the top of the drop, whoever drops without it is.
    dungeon::Plan keyed = dungeon::make_smallest_plan();
    keyed.rooms.insert(keyed.rooms.end(), 2, dungeon::RoomKind::Plain);
    keyed.passages = {
        {.from = dungeon::kStartRoom, .to = 2, .kind = PassageKind::Open, .lock = dungeon::kNoLock},
        {.from = 2, .to = 3, .kind = PassageKind::Drop, .lock = dungeon::kNoLock},
        {.from = 3, .to = dungeon::kGoalRoom, .kind = PassageKind::Open, .lock = 0},
    };
    keyed.keys = {3};
    expect(dungeon::is_solvable(keyed) && walks_all(keyed, dungeon::find_tour(keyed)),
           "a plan with a key beside its door, past a drop, is sound");
    keyed.keys = {2};
    expect(!dungeon::is_solvable(keyed),
           "one with the key left behind at the top of the drop is not");
    // A drop past a door to a room off to one side, with the key on the far
    // side of the drop from the start. The goal is always in reach, but a
    // walk that took the drop before the side room could not go back for
    // it. A tour goes to the side room first.
    dungeon::Plan aside = dungeon::make_smallest_plan();
    aside.rooms.insert(aside.rooms.end(), 3, dungeon::RoomKind::Plain);
    aside.passages = {
        {.from = dungeon::kStartRoom, .to = 2, .kind = PassageKind::Open, .lock = dungeon::kNoLock},
        {.from = 2, .to = 3, .kind = PassageKind::Drop, .lock = dungeon::kNoLock},
        {.from = 2, .to = 3, .kind = PassageKind::Open, .lock = 0},
        {.from = 2, .to = 4, .kind = PassageKind::Open, .lock = dungeon::kNoLock},
        {.from = 3, .to = dungeon::kGoalRoom, .kind = PassageKind::Open, .lock = dungeon::kNoLock},
    };
    aside.keys = {3};
    expect(dungeon::is_solvable(aside) && dungeon::has_complete_tour(aside) &&
               walks_all(aside, dungeon::find_tour(aside)),
           "a tour does not take a drop that would leave a way behind it untaken");
    keyed.passages.at(1).kind = PassageKind::Open;
    expect(dungeon::is_solvable(keyed) && walks_all(keyed, dungeon::find_tour(keyed)),
           "unless the drop is a way that can be walked back up");
    keyed.keys = {dungeon::kGoalRoom};
    expect(!dungeon::is_solvable(keyed), "a plan whose key lies beyond its own door is not sound");
    keyed.keys = {2};
    keyed.passages.at(0).lock = 0;
    expect(!dungeon::is_solvable(keyed), "nor one with two doors to one key");
    keyed.passages.at(0).lock = dungeon::kNoLock;
    keyed.passages.at(1) = {.from = 2, .to = 3, .kind = PassageKind::Drop, .lock = 0};
    keyed.passages.at(2).lock = dungeon::kNoLock;
    expect(!dungeon::is_solvable(keyed), "nor one with a door on a drop");
}

// Whether every lock of a plan has one door, on an open way, and a key in a
// room that is not the goal.
bool well_locked(const dungeon::Plan& plan) {
    bool good = plan.keys.size() <= dungeon::kMaxLocks;
    for (std::size_t key = 0; key < plan.keys.size(); ++key) {
        const auto doors = std::ranges::count_if(plan.passages, [key](const dungeon::Passage& way) {
            return way.lock == key && way.kind == dungeon::PassageKind::Open;
        });
        good = good && doors == 1 && plan.keys.at(key) < plan.rooms.size() &&
               plan.keys.at(key) != dungeon::kGoalRoom;
    }
    return good;
}

// Bigger plans, where a drop is more often a way of no return for whoever
// has not fetched a key first.
void check_bigger_plans() {
    bool bigger = true;
    for (const std::size_t rooms : {std::size_t{18}, std::size_t{24}}) {
        for (std::uint64_t seed = 1; seed <= 200; ++seed) {
            const dungeon::Plan plan = dungeon::generate_plan(seed, rooms);
            bigger = bigger && dungeon::is_solvable(plan) && dungeon::has_complete_tour(plan) &&
                     walks_all(plan, dungeon::find_tour(plan)) && plan.rooms.size() <= rooms;
        }
    }
    expect(bigger, "and so it is of plans of up to eighteen and twenty-four rooms");
}

// The plans that are made, five hundred of them.
void check_made_plans() {
    using dungeon::PassageKind;
    bool all_sound = true;
    bool sized = true;
    bool ends = true;
    bool locked = true;
    int with_locks = 0;
    bool toured = true;
    bool repeats = true;
    int with_drops = 0;
    std::set<std::pair<std::vector<dungeon::Passage>, std::size_t>> different;
    for (std::uint64_t seed = 1; seed <= 100; ++seed) {
        const dungeon::Plan plan = dungeon::generate_plan(seed);
        all_sound = all_sound && dungeon::is_solvable(plan);
        sized = sized && plan.rooms.size() >= 3 && plan.rooms.size() <= 12 &&
                plan.rooms.at(dungeon::kStartRoom) == dungeon::RoomKind::Start &&
                plan.rooms.at(dungeon::kGoalRoom) == dungeon::RoomKind::Goal;
        for (std::size_t room = 0; room < plan.rooms.size(); ++room) {
            const auto ways =
                std::ranges::count_if(plan.passages, [room](const dungeon::Passage& way) {
                    return way.from == room || way.to == room;
                });
            const bool is_goal = room == dungeon::kGoalRoom;
            sized = sized && ways >= 1 && ways <= (room == dungeon::kStartRoom ? 2 : 3);
            ends = ends && (!is_goal || ways == 1);
        }
        ends = ends && std::ranges::none_of(plan.passages, [](const dungeon::Passage& way) {
                   return way.from == dungeon::kGoalRoom;
               });
        with_drops += std::ranges::any_of(
                          plan.passages,
                          [](const dungeon::Passage& way) { return way.kind == PassageKind::Drop; })
                          ? 1
                          : 0;
        locked = locked && well_locked(plan);
        with_locks += plan.keys.empty() ? 0 : 1;
        toured = toured && walks_all(plan, dungeon::find_tour(plan));
        repeats = repeats && plan == dungeon::generate_plan(seed);
        different.emplace(plan.passages, plan.rooms.size());
    }
    expect(all_sound, "every plan that is made is sound");
    expect(sized, "has three to twelve rooms, none with more ways than it may have");
    expect(ends, "and ends at its goal, which has one way and that into it");
    expect(with_drops > 20 && with_drops < 100, "some plans have a drop in them and some none");
    expect(locked, "every lock of a plan has one door, on an open way, and a key in a room");
    expect(with_locks > 20 && with_locks < 100, "some plans have a locked door and some none");
    expect(toured, "a tour of a plan takes every way, with the key for every door, to the goal");
    expect(repeats, "a seed makes the same plan every time");
    expect(different.size() > 80, "and different seeds make different plans");
    check_bigger_plans();
}

// The parts of two boxes that are in both: whether there is any, more than
// a face.
bool share_space(const world::Box& a, const world::Box& b) {
    const auto apart = [](std::int32_t a_low, std::int32_t a_size, std::int32_t b_low,
                          std::int32_t b_size) {
        return a_low + a_size <= b_low || b_low + b_size <= a_low;
    };
    return !apart(a.low.x, a.size.x, b.low.x, b.size.x) &&
           !apart(a.low.y, a.size.y, b.low.y, b.size.y) &&
           !apart(a.low.z, a.size.z, b.low.z, b.size.z);
}

// What has to be so of one dungeon that was made by rule.
struct MadeChecks {
    bool sound = true;
    bool pieces = true;
    bool spaces = true;
    bool apart = true;
    bool placed = true;
    bool hollow = true;
    bool circuit = true;
    bool way_out = true;
    bool locks = true;
};

// The way out of a dungeon made by rule: one portal, whose doorway faces
// the way it is come up to and stands across where the gold was, at the end
// of the circuit but one, with the last place a metre beyond it: the whole
// doorway in the air of a room, clear of anything solid. It leads out onto
// the field, to somewhere with something to stand on and room to stand.
bool way_out_right(const world::Level& dungeon) {
    const auto spaces_at = [&dungeon](const Position& place) {
        return std::ranges::count_if(dungeon.spaces, [&place](const world::Space& space) {
            return world::is_inside(space, place);
        });
    };
    bool right = dungeon.portals.size() == 1;
    for (const world::Portal& portal : dungeon.portals) {
        const bool faces_east = portal.facing % 2U == 0;
        for (const float aside : {-0.9F, 0.0F, 0.9F}) {
            for (const float up :
                 {0.1F, world::kPortalHeight * 0.5F, world::kPortalHeight - 0.1F}) {
                const Position in = world::add_offset(
                    portal.position, faces_east ? Vec3{0.0F, up, aside} : Vec3{aside, up, 0.0F});
                right = right && spaces_at(in) == 1 && solid_at(dungeon, in) == 0;
            }
        }
        const Vec3 onto =
            world::get_offset(portal.position, dungeon.circuit.at(dungeon.positions_to_gold - 2));
        const Vec3 beyond =
            world::get_offset(portal.position, dungeon.circuit.at(dungeon.positions_to_gold - 1));
        const Position stood = world::add_offset(portal.to, {0.0F, 0.8F, 0.0F});
        right = right && std::abs(onto.x) < 0.01F && std::abs(onto.y) < 0.01F &&
                std::abs(onto.z) < 0.01F && std::abs(beyond.y) < 0.01F &&
                std::abs(std::hypot(beyond.x, beyond.z) - 1.0F) < 0.01F &&
                std::abs(faces_east ? beyond.z : beyond.x) < 0.01F && spaces_at(stood) == 0 &&
                world::is_inside(dungeon.sky, portal.to) && solid_at(dungeon, stood) == 0 &&
                solid_at(dungeon, world::add_offset(portal.to, {0.0F, -0.25F, 0.0F})) == 1;
    }
    return right;
}

void check_made(const dungeon::GeneratedDungeon& made, MadeChecks& found) {
    const world::Level& dungeon = made.level;
    found.sound = found.sound && dungeon::is_solvable(made.plan) && made.attempts >= 1;

    // Every piece takes up some space, and no two the same space.
    for (std::size_t i = 0; i < dungeon.pieces.size(); ++i) {
        const Vec3 size = dungeon.pieces.at(i).size;
        found.pieces = found.pieces && size.x > 0.0F && size.y > 0.0F && size.z > 0.0F;
        for (std::size_t j = i + 1; j < dungeon.pieces.size(); ++j) {
            found.pieces =
                found.pieces && !world::is_overlapping(dungeon.pieces.at(i), dungeon.pieces.at(j));
        }
    }

    // A space for every room and every way, and two more for the way in:
    // the passage from the west face to the start, and the trench down to
    // it, which is the only one open to the sky. No two share any air.
    found.spaces =
        found.spaces &&
        dungeon.spaces.size() == made.plan.rooms.size() + made.plan.passages.size() + 2 &&
        dungeon.open_space_count == 1;
    std::vector<world::Box> boxes;
    for (const world::Space& space : dungeon.spaces) {
        found.spaces = found.spaces && !space.boxes.empty();
        boxes.insert(boxes.end(), space.boxes.begin(), space.boxes.end());
    }
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        for (std::size_t j = i + 1; j < boxes.size(); ++j) {
            found.apart = found.apart && !share_space(boxes.at(i), boxes.at(j));
        }
    }

    // The start is out on the field, in no space, and every place of the
    // circuit below the field is in the air of one space, with nothing
    // solid where a body would be.
    const auto spaces_at = [&dungeon](const Position& feet) {
        const Position middle = world::add_offset(feet, {0.0F, 0.8F, 0.0F});
        return std::ranges::count_if(dungeon.spaces, [&middle](const world::Space& space) {
            return world::is_inside(space, middle);
        });
    };
    found.placed = found.placed && spaces_at(dungeon.start) == 0;
    for (const Position& place : dungeon.circuit) {
        const bool below = world::get_offset(dungeon.start, place).y < -0.25F;
        found.placed = found.placed && spaces_at(place) == (below ? 1 : 0) &&
                       solid_at(dungeon, world::add_offset(place, {0.0F, 0.8F, 0.0F})) == 0;
    }
    for (const world::Box& box : boxes) {
        const Vec3 size = world::convert_to_metres(box.size);
        const Position top = world::add_offset(world::make_position(box.low),
                                               {size.x * 0.5F, size.y - 0.25F, size.z * 0.5F});
        found.hollow = found.hollow && solid_at(dungeon, top) == 0;
    }

    // The circuit comes to the gold last but one, and ends where it began.
    found.circuit = found.circuit && dungeon.circuit.size() >= 4 &&
                    dungeon.positions_to_gold + 1 == dungeon.circuit.size() &&
                    same(dungeon.circuit.back(), dungeon.start) &&
                    made.drops.size() == static_cast<std::size_t>(std::ranges::count_if(
                                             made.plan.passages, [](const dungeon::Passage& way) {
                                                 return way.kind == dungeon::PassageKind::Drop;
                                             }));

    found.way_out = found.way_out && way_out_right(dungeon);
}

// The doors and keys of a dungeon that was made by rule: one of each for
// every lock of its plan, the door wholly in the air of one space and the
// key lying on a floor in one, with nothing solid at either. The floor is
// looked for a little to one side of the key, which may lie over the line
// where two blocks of rock meet.
void check_made_locks(const dungeon::GeneratedDungeon& made, MadeChecks& found) {
    const world::Level& dungeon = made.level;
    const auto spaces_at = [&dungeon](const Position& point) {
        return std::ranges::count_if(dungeon.spaces, [&point](const world::Space& space) {
            return world::is_inside(space, point);
        });
    };
    // Something carried, as a number or as so many metres each way.
    const auto carried = [](const world::LevelObject& content, std::string_view name) {
        const auto at =
            std::ranges::find(content.values, name, [](const auto& each) { return each.first; });
        return at != content.values.end() ? &at->second : nullptr;
    };
    // Which lock each key is of, and each door, in the order they are in.
    std::vector<double> keys;
    std::vector<double> doors;
    for (const world::LevelObject& content : dungeon.objects) {
        const auto* which = carried(content, "lock");
        const double* lock = which != nullptr ? std::get_if<double>(which) : nullptr;
        if (lock == nullptr) {
            found.locks = false;
        } else if (content.kind == "key") {
            keys.push_back(*lock);
            const Position key = world::add_offset(content.position, {0.0F, 0.8F, 0.0F});
            found.locks =
                found.locks && spaces_at(key) == 1 && solid_at(dungeon, key) == 0 &&
                solid_at(dungeon, world::add_offset(content.position, {0.1F, -0.25F, 0.1F})) == 1;
        } else if (content.kind == "door") {
            doors.push_back(*lock);
            const auto* box = carried(content, "box");
            const Vec3* size = box != nullptr ? std::get_if<Vec3>(box) : nullptr;
            const Position door = size != nullptr
                                      ? world::add_offset(content.position, *size * 0.5F)
                                      : content.position;
            found.locks = found.locks && size != nullptr && size->x > 0.0F && size->y > 0.0F &&
                          size->z > 0.0F && spaces_at(door) == 1 && solid_at(dungeon, door) == 0;
        }
    }
    std::vector<double> locks(made.plan.keys.size());
    std::ranges::generate(locks, [next = 0.0]() mutable { return next++; });
    found.locks =
        found.locks && keys == locks && doors == locks && made.doors.size() == locks.size();
}

// A point of a room piece's block, in cells, as somewhere half a cell on
// from it each way: whether that is in the piece's air, and whether it is in
// something that stands there.
bool in_boxes(const std::vector<world::Box>& boxes, Cell point) {
    return std::ranges::any_of(boxes, [point](const world::Box& box) {
        return point.x >= box.low.x && point.x < box.low.x + box.size.x && point.y >= box.low.y &&
               point.y < box.low.y + box.size.y && point.z >= box.low.z &&
               point.z < box.low.z + box.size.z;
    });
}

std::vector<world::Box> things_of(const dungeon::RoomDesign& piece) {
    std::vector<world::Box> boxes;
    boxes.reserve(piece.parts.size());
    for (const dungeon::RoomPart& thing : piece.parts) {
        boxes.push_back(thing.box);
    }
    return boxes;
}

// Whether a place of a piece is one to stand at: air over it for a body,
// nothing standing in that air, and under it the floor or the top of a
// thing.
bool stood_at(const dungeon::RoomDesign& piece, Cell place) {
    const std::vector<world::Box> things = things_of(piece);
    const Cell body = place + Cell(0, 1, 0);
    const Cell under = place + Cell(0, -1, 0);
    return in_boxes(piece.air, body) && !in_boxes(things, body) &&
           (!in_boxes(piece.air, under) || in_boxes(things, under));
}

// Whether none of a piece's air is in the way of a passage outside one of
// its doorways: from the sill to the edge of the block, which is `to_edge`
// cells off, the width of a passage and the whole height of the block.
bool clear_outside(const dungeon::RoomDesign& piece, const dungeon::Doorway& doorway,
                   std::int32_t to_edge) {
    const Cell out = dungeon::get_direction(doorway.side);
    const Cell sill = doorway.sill;
    const bool east_west = out.x != 0;
    const bool onwards = out.x + out.z > 0;
    bool good = true;
    for (std::int32_t step = onwards ? 0 : 1; step <= to_edge - (onwards ? 1 : 0); ++step) {
        for (std::int32_t side = -dungeon::kPassageHalfWidth; side < dungeon::kPassageHalfWidth;
             ++side) {
            for (std::int32_t up = 0; up < piece.size.y * dungeon::kFloorCells; ++up) {
                const Cell point = Cell(sill.x, up, sill.z) + Cell(out.x * step, 0, out.z * step) +
                                   Cell(east_west ? 0 : side, 0, east_west ? side : 0);
                good = good && !in_boxes(piece.air, point);
            }
        }
    }
    return good;
}

// Whether a doorway of a piece is as a doorway has to be: on the line
// through the middle of a column and on a floor, far enough in from the
// edge of the block, with the room's air just inside it and none of the
// piece's air in the way of a passage outside it, and with floors enough
// over it for a passage, and for a drop if it takes one.
bool doorway_is_sound(const dungeon::RoomDesign& piece, const dungeon::Doorway& doorway) {
    const Cell out = dungeon::get_direction(doorway.side);
    const Cell sill = doorway.sill;
    const bool east_west = out.x != 0;
    const std::int32_t across = east_west ? sill.z : sill.x;
    const std::int32_t along = east_west ? sill.x : sill.z;
    const std::int32_t block = (east_west ? piece.size.x : piece.size.z) * dungeon::kColumnCells;
    const std::int32_t to_edge = out.x + out.z > 0 ? block - along : along;
    const std::int32_t floor = sill.y / dungeon::kFloorCells;
    bool good = across % dungeon::kColumnCells == dungeon::kColumnCells / 2 &&
                sill.y % dungeon::kFloorCells == 0 && to_edge >= dungeon::kDoorwayInset &&
                floor + 2 <= piece.size.y && (!doorway.takes_drop || floor + 3 <= piece.size.y);
    // Just inside, at the foot and the head of a passage, and one floor up
    // if a drop comes in there.
    const bool onwards = out.x + out.z > 0;
    const Cell inside = onwards ? sill - out : sill;
    good = good && in_boxes(piece.air, inside + Cell(0, 1, 0)) &&
           in_boxes(piece.air, inside + Cell(0, dungeon::kPassageHeight - 1, 0)) &&
           (!doorway.takes_drop ||
            in_boxes(piece.air,
                     inside + Cell(0, dungeon::kFloorCells + dungeon::kPassageHeight - 1, 0)));
    return good && clear_outside(piece, doorway, to_edge);
}

// Whether a piece is put together as one has to be.
bool piece_is_sound(const dungeon::RoomDesign& piece) {
    const Cell block = {piece.size.x * dungeon::kColumnCells, piece.size.y * dungeon::kFloorCells,
                        piece.size.z * dungeon::kColumnCells};
    bool good = piece.size.x > 0 && piece.size.y > 0 && piece.size.z > 0 && !piece.air.empty() &&
                piece.paths.size() == piece.doorways.size() && !piece.doorways.empty() &&
                stood_at(piece, piece.hub) && (piece.keys.size() >= 3 || !piece.gold_path.empty());
    // Its air is in its block, with rock left at the edges, and no two
    // boxes of it share any.
    for (std::size_t i = 0; i < piece.air.size(); ++i) {
        const world::Box& air = piece.air.at(i);
        good = good && air.low.x >= 4 && air.low.y >= 0 && air.low.z >= 4 &&
               air.low.x + air.size.x <= block.x - 4 && air.low.y + air.size.y <= block.y &&
               air.low.z + air.size.z <= block.z - 4;
        for (std::size_t j = i + 1; j < piece.air.size(); ++j) {
            good = good && !share_space(air, piece.air.at(j));
        }
    }
    // What stands in it stands in its air.
    for (const dungeon::RoomPart& thing : piece.parts) {
        good = good && in_boxes(piece.air, thing.box.low) &&
               in_boxes(piece.air, thing.box.low + thing.box.size - Cell(1, 1, 1));
    }
    for (std::size_t door = 0; door < piece.doorways.size(); ++door) {
        const std::vector<Cell>& path = piece.paths.at(door);
        const Cell sill = piece.doorways.at(door).sill;
        good = good && doorway_is_sound(piece, piece.doorways.at(door)) && !path.empty() &&
               path.back() == piece.hub && path.front().y == sill.y &&
               std::abs(path.front().x - sill.x) + std::abs(path.front().z - sill.z) <= 3;
        for (const Cell place : path) {
            good = good && stood_at(piece, place);
        }
    }
    for (const Cell key : piece.keys) {
        good = good && stood_at(piece, key) && key.y == piece.hub.y;
    }
    for (const Cell place : piece.gold_path) {
        good = good && stood_at(piece, place);
    }
    return good;
}

void check_room_pieces() {
    bool sound = true;
    bool turns = true;
    int starts = 0;
    int goals = 0;
    int drops = 0;
    for (const dungeon::RoomDesign& piece : dungeon::get_room_designs()) {
        const dungeon::RoomDesign round = dungeon::rotate_design(piece, 4);
        for (std::uint32_t quarters = 0; quarters < 4; ++quarters) {
            sound = sound && piece_is_sound(dungeon::rotate_design(piece, quarters));
        }
        turns =
            turns && round.size == piece.size && round.hub == piece.hub &&
            round.air.front().low == piece.air.front().low &&
            round.doorways.front().sill == piece.doorways.front().sill &&
            round.doorways.front().side == piece.doorways.front().side &&
            dungeon::rotate_design(piece, 1).size ==
                Cell(piece.size.z, piece.size.y, piece.size.x) &&
            dungeon::rotate_design(piece, 1).doorways.front().side ==
                dungeon::get_opposite_side(dungeon::rotate_design(piece, 3).doorways.front().side);
        starts += piece.can_be_start ? 1 : 0;
        goals += piece.gold_path.empty() ? 0 : 1;
        drops += std::ranges::any_of(piece.doorways,
                                     [](const dungeon::Doorway& door) { return door.takes_drop; })
                     ? 1
                     : 0;
    }
    expect(sound, "every room piece, turned every way, is put together as one has to be");
    expect(turns, "a piece turned four times is as it was, and turned once has its sides turned");
    expect(starts > 0 && goals > 0 && drops > 0,
           "there are pieces to start in, to end in and to drop into");

    // Each by itself in rock: every place of its circuit is in its one
    // space with nothing solid there.
    bool placed = true;
    const std::vector<world::Level> trials =
        dungeon::make_design_test_levels(dungeon::kFirstDungeonBase);
    for (const world::Level& trial : trials) {
        placed = placed && trial.spaces.size() == 1 && !trial.circuit.empty();
        for (const Position& place : trial.circuit) {
            const Position middle = world::add_offset(place, {0.0F, 0.8F, 0.0F});
            placed = placed && world::is_inside(trial.spaces.front(), middle) &&
                     solid_at(trial, middle) == 0;
        }
    }
    expect(placed && trials.size() == dungeon::get_room_designs().size(),
           "each piece by itself in rock has a circuit of places to stand in it");
}

// The pieces of a dungeon that are wholly outside its envelope, in the
// order they come in.
std::vector<world::Piece> pieces_outside(const world::Level& dungeon, const world::Box& envelope) {
    std::vector<world::Piece> outside;
    const Vec3 size = world::convert_to_metres(envelope.size);
    for (const world::Piece& piece : dungeon.pieces) {
        const world::Bounds bounds = world::get_bounds(piece);
        const Vec3 low = world::get_offset(world::make_position(envelope.low), bounds.low);
        const Vec3 high = low + bounds.size;
        const bool apart = high.x <= 0.0F || high.y <= 0.0F || high.z <= 0.0F || low.x >= size.x ||
                           low.y >= size.y || low.z >= size.z;
        if (apart) {
            outside.push_back(piece);
        }
    }
    return outside;
}

// What is so of dungeons because of their envelopes: none of a dungeon's
// roofed air is outside its envelope; everything outside is the same
// whatever the seed; and envelopes of other shapes hold dungeons too.
void check_made_envelopes() {
    const world::Box envelope = dungeon::make_default_envelope(dungeon::kFirstDungeonBase);
    const dungeon::GeneratedDungeon first = dungeon::generate_dungeon(1, envelope);
    bool within = true;
    bool same_outside = true;
    for (std::uint64_t seed = 1; seed <= 32; ++seed) {
        const dungeon::GeneratedDungeon made = dungeon::generate_dungeon(seed, envelope);
        const world::Level& dungeon = made.level;
        for (std::size_t space = 0; space + dungeon.open_space_count < dungeon.spaces.size();
             ++space) {
            for (const world::Box& box : dungeon.spaces.at(space).boxes) {
                const Cell low = box.low - envelope.low;
                const Cell high = low + box.size;
                within = within && low.x >= 0 && low.y >= 0 && low.z >= 0 &&
                         high.x <= envelope.size.x && high.y <= envelope.size.y &&
                         high.z <= envelope.size.z;
            }
        }
        const world::Box& trench = dungeon.spaces.back().boxes.front();
        const world::Box& first_trench = first.level.spaces.back().boxes.front();
        same_outside = same_outside && same(dungeon.start, first.level.start) &&
                       same(dungeon.portals.front().to, first.level.portals.front().to) &&
                       trench.low == first_trench.low && trench.size == first_trench.size &&
                       same(dungeon.circuit.front(), first.level.circuit.front());
    }
    expect(within, "none of a dungeon's roofed air is outside its envelope");
    expect(same_outside, "what is outside the envelope is the same whatever the seed");
    // And the same pieces of rock, one for one: the shell round the
    // envelope is made without regard to what is in it.
    bool same_shell = true;
    const std::vector<world::Piece> shell = pieces_outside(first.level, envelope);
    for (std::uint64_t seed = 2; seed <= 16; ++seed) {
        const dungeon::GeneratedDungeon made = dungeon::generate_dungeon(seed, envelope);
        const std::vector<world::Piece> other = pieces_outside(made.level, envelope);
        same_shell = same_shell && other.size() == shell.size();
        for (std::size_t i = 0; same_shell && i < shell.size(); ++i) {
            same_shell = same(shell.at(i).position, other.at(i).position) &&
                         shell.at(i).size == other.at(i).size &&
                         shell.at(i).shape == other.at(i).shape;
        }
    }
    expect(same_shell && shell.size() > 4,
           "the rock outside the envelope is the same pieces whatever the seed");
    // The way in comes through the west face where the envelope says: at
    // the end of the trench, at its foot.
    const world::Box& trench = first.level.spaces.back().boxes.front();
    const Vec3 to_mouth = world::get_offset(
        world::make_position(trench.low + Cell(trench.size.x, 0, trench.size.z / 2)),
        dungeon::get_entrance(envelope));
    expect(to_mouth == Vec3(), "the way in comes through the west face where the envelope says");

    // A shaft, a gallery, the least there can be, and some that are deep
    // for their width, which hold fewer rooms than their size suggests.
    const std::array shapes = {
        Cell(2, 16, 2), Cell(8, 5, 1),  Cell(2, 5, 1),
        Cell(6, 10, 3), Cell(4, 16, 4), Cell(3, 31, 3),
    };
    MadeChecks found;
    std::size_t most_rooms = 0;
    std::size_t least_rooms = 99;
    bool fitted = true;
    for (const Cell shape : shapes) {
        const Cell size(shape.x * dungeon::kColumnCells, shape.y * dungeon::kFloorCells,
                        shape.z * dungeon::kColumnCells);
        const world::Box other = {.low = dungeon::kFirstDungeonBase, .size = size};
        for (std::uint64_t seed = 1; seed <= 12; ++seed) {
            const dungeon::GeneratedDungeon made = dungeon::generate_dungeon(seed, other);
            check_made(made, found);
            check_made_locks(made, found);
            most_rooms = std::max(most_rooms, made.plan.rooms.size());
            least_rooms = std::min(least_rooms, made.plan.rooms.size());
            // One of the plans made for it fitted: it was not left with the
            // smallest plan for want of any other.
            fitted = fitted && made.attempts <= 24 * 8;
        }
    }
    expect(found.sound && found.pieces && found.spaces && found.apart && found.placed &&
               found.hollow && found.circuit && found.way_out && found.locks,
           "envelopes of other shapes hold dungeons that are as dungeons have to be");
    expect(least_rooms == 2 && most_rooms > 8,
           "a small envelope holds a small dungeon and a big one a bigger");
    expect(fitted, "none of them had to fall back on the smallest plan");
    const auto refused = [](Cell size) {
        try {
            static_cast<void>(
                dungeon::generate_dungeon(1, {.low = dungeon::kFirstDungeonBase, .size = size}));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    expect(refused({40, 64, 160}), "an envelope too small for a dungeon is refused");
    expect(refused({160, 32 * dungeon::kFloorCells, 160}) &&
               !refused({160, dungeon::kMaxEnvelopeFloors * dungeon::kFloorCells, 160}),
           "and so is one of more floors than a dungeon can have, but not one of that many");
}

// Whether any box of a dungeon's roofed spaces is over another: across the
// same ground, and wholly above it.
bool has_one_over_another(const world::Level& dungeon) {
    std::vector<world::Box> boxes;
    for (std::size_t space = 0; space + dungeon.open_space_count < dungeon.spaces.size(); ++space) {
        const std::vector<world::Box>& of = dungeon.spaces.at(space).boxes;
        boxes.insert(boxes.end(), of.begin(), of.end());
    }
    const auto over = [](const world::Box& a, const world::Box& b) {
        return a.low.x < b.low.x + b.size.x && b.low.x < a.low.x + a.size.x &&
               a.low.z < b.low.z + b.size.z && b.low.z < a.low.z + a.size.z &&
               a.low.y >= b.low.y + b.size.y;
    };
    return std::ranges::any_of(boxes, [&](const world::Box& a) {
        return std::ranges::any_of(boxes, [&](const world::Box& b) { return over(a, b); });
    });
}

// What goes through a portal comes out as far from where it leads, turned
// as the portal turns, and through and back by one that turns the other way
// it is exactly where it was. A doorway is gone through across it, within
// it, from either side.
void check_portals() {
    const Position at = world::make_position(Cell(5000, 40, -7000));
    const Position far = world::make_position(Cell(900'000, 60, 300'000));
    const world::Portal there{.position = at, .facing = 0, .to = far, .quarter_turns = 1};
    const world::Portal back{.position = far, .facing = 0, .to = at, .quarter_turns = 3};
    const Position here = world::add_offset(at, {0.3F, 1.1F, -0.7F});
    const Position out = world::get_exit_position(there, here);
    const Vec3 off = world::get_offset(far, out);
    const Position again = world::get_exit_position(back, out);
    expect(std::abs(off.x - 0.7F) < 1e-5F && std::abs(off.y - 1.1F) < 1e-5F &&
               std::abs(off.z - 0.3F) < 1e-5F && world::get_offset(here, again) == Vec3(),
           "what goes through a portal comes out turned as it turns, and back again exactly");
    expect(world::rotate_quarters({1.0F, 2.0F, 3.0F}, 1) == Vec3(-3.0F, 2.0F, 1.0F) &&
               world::rotate_quarters(world::rotate_quarters({1.0F, 2.0F, 3.0F}, 3), 1) ==
                   Vec3(1.0F, 2.0F, 3.0F),
           "a quarter turn takes east to south, exactly");

    const auto across = [&](const world::Portal& portal, Vec3 from, Vec3 to) {
        return world::is_portal_crossed(portal, world::add_offset(at, from),
                                        world::add_offset(at, to));
    };
    const world::Portal east{.position = at, .facing = 0, .to = far, .quarter_turns = 0};
    const world::Portal south{.position = at, .facing = 1, .to = far, .quarter_turns = 0};
    expect(across(east, {-0.1F, 0.8F, 0.5F}, {0.1F, 0.8F, 0.5F}) &&
               across(east, {0.1F, 0.8F, -0.9F}, {-0.1F, 0.8F, -0.9F}) &&
               !across(east, {-0.1F, 0.8F, 1.2F}, {0.1F, 0.8F, 1.2F}) &&
               !across(east, {-0.1F, 3.2F, 0.0F}, {0.1F, 3.2F, 0.0F}) &&
               !across(east, {-0.3F, 0.8F, 0.0F}, {-0.1F, 0.8F, 0.0F}) &&
               !across(east, {0.0F, 0.8F, -0.3F}, {0.0F, 0.8F, 0.3F}) &&
               across(south, {0.5F, 0.8F, -0.1F}, {0.5F, 0.8F, 0.1F}) &&
               !across(south, {-0.1F, 0.8F, 0.5F}, {0.1F, 0.8F, 0.5F}),
           "a doorway that faces a way is gone through across it, within it, either way");
}

void check_made_dungeons() {
    MadeChecks found;
    std::uint32_t most_tries = 0;
    int stacked = 0;
    for (std::uint64_t seed = 1; seed <= 64; ++seed) {
        const dungeon::GeneratedDungeon made = dungeon::generate_dungeon(
            seed, dungeon::make_default_envelope(dungeon::kFirstDungeonBase));
        check_made(made, found);
        check_made_locks(made, found);
        stacked += has_one_over_another(made.level) ? 1 : 0;
        most_tries = std::max(most_tries, made.attempts);
    }
    expect(found.sound, "every dungeon that is made is of a sound plan");
    expect(found.pieces, "every piece of one has a size, and no two overlap");
    expect(found.spaces,
           "it has a space for each room, each way and the way in, none of too many boxes");
    expect(found.apart, "no two boxes of its spaces share any air");
    expect(found.placed, "each place on its circuit is in one space, or out on the field");
    expect(found.hollow, "the top of every box of every space is empty");
    expect(found.circuit,
           "its circuit comes to the gold and ends at the start, and its drops are known");
    expect(found.way_out, "the gold is a way out, which leads to somewhere to stand on the field");
    expect(found.locks, "each lock has a door in the air of a passage and a key on a floor");
    expect(most_tries < 24 * 8, "none had to fall back on the smallest plan");
    expect(stacked > 0 && stacked < 64, "some have one hollow over another and some none");
    check_made_envelopes();

    // The same seed is the same dungeon, here or a long way off; another
    // seed is another dungeon.
    const Cell shift = world::get_first_cell(Sector(60'000, -5, -40'000));
    bool repeats = true;
    bool moves = true;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        const dungeon::GeneratedDungeon here = dungeon::generate_dungeon(
            seed, dungeon::make_default_envelope(dungeon::kFirstDungeonBase));
        const dungeon::GeneratedDungeon again = dungeon::generate_dungeon(
            seed, dungeon::make_default_envelope(dungeon::kFirstDungeonBase));
        const dungeon::GeneratedDungeon there = dungeon::generate_dungeon(
            seed, dungeon::make_default_envelope(dungeon::kFirstDungeonBase + shift));
        repeats = repeats && here.plan == again.plan &&
                  here.level.pieces.size() == again.level.pieces.size() &&
                  here.level.circuit.size() == again.level.circuit.size();
        moves = moves && here.level.pieces.size() == there.level.pieces.size();
        for (std::size_t i = 0; repeats && moves && i < here.level.pieces.size(); ++i) {
            const world::Piece& a = here.level.pieces.at(i);
            const world::Piece& b = again.level.pieces.at(i);
            const world::Piece& c = there.level.pieces.at(i);
            repeats = a.shape == b.shape && a.surface == b.surface && a.high_side == b.high_side &&
                      a.size == b.size && same(a.position, b.position);
            moves = a.shape == c.shape && a.size == c.size &&
                    world::get_cell(a.position) + shift == world::get_cell(c.position) &&
                    same(a.position.offset, c.position.offset);
        }
    }
    expect(repeats, "a seed makes the same dungeon every time");
    expect(moves, "and the same dungeon wherever it is put");
    const dungeon::GeneratedDungeon one =
        dungeon::generate_dungeon(1, dungeon::make_default_envelope(dungeon::kFirstDungeonBase));
    const dungeon::GeneratedDungeon two =
        dungeon::generate_dungeon(2, dungeon::make_default_envelope(dungeon::kFirstDungeonBase));
    expect(!(one.plan == two.plan) || one.level.pieces.size() != two.level.pieces.size(),
           "another seed makes another dungeon");
}

// A map with nothing wrong with it: one column of squares is under the sea,
// the thirteenth, and the water of every other square runs west to it, all
// the way round the world for most of them, from land that is 20 m higher
// for each square further up. A river of three nodes runs west down the
// ninth row. `first` is the column the river starts in, and `across` how
// many squares the grid has each way.
constexpr std::int32_t kSeaColumn = 12;
constexpr std::uint8_t kWest = 4;
land::Map sound_map(std::int32_t first, std::int32_t across = 16) {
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
            // No beds: rock of one kind all the way up, with rain enough
            // for soil.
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

bool finds(const land::Map& map, std::string_view fault) {
    const std::vector<std::string> faults = land::find_map_faults(map);
    return std::ranges::any_of(
        faults, [&](const std::string& found) { return found.find(fault) != std::string::npos; });
}

void check_map() {
    const land::Map good = sound_map(8);
    expect(land::find_map_faults(good).empty(), "a sound map has no faults");
    expect(land::find_map_faults(sound_map(1)).empty(),
           "a river may cross the edge of the grid, since the grid meets itself there");

    land::Map map = good;
    map.rivers[1].height = 400;
    expect(finds(map, "uphill"), "a river that runs uphill is found");
    map = good;
    map.rivers[1].flow = 5;
    expect(finds(map, "loses water"), "a river that loses water is found");
    map = good;
    for (land::Map::Node& node : map.rivers) {
        node.height = 100;
        node.flow = 10;
    }
    map.rivers[2].down = 0;
    expect(finds(map, "ring"), "a river that comes back on itself is found");
    map = good;
    map.rivers[0].x += 5 * land::get_square_size(map);
    expect(finds(map, "jumps"), "a river that jumps is found");
    map = good;
    map.lakes.push_back({.x = 0, .z = 0, .level = map.rivers[0].height, .square_count = 1});
    map.rivers[0].lake = 0;
    expect(land::find_map_faults(map).empty(), "a river may run under a lake at the lake's level");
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
    const std::int32_t between = good.rivers[0].x - (land::get_square_size(good) / 2);
    for (const std::int32_t side : {-1, 1}) {
        map.rivers.push_back({
            .x = between,
            .z = good.rivers[0].z + (side * (land::get_square_size(good) / 2)),
            .height = 300 - (side * 20),
            .flow = 5,
            .down = side < 0 ? static_cast<std::uint32_t>(map.rivers.size() + 1) : land::Map::kNone,
            .lake = land::Map::kNone,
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
    expect(!land::find_map_faults(map).empty(), "a grid of the wrong size is found");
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

    const check::Folder folder("worldcheck");
    const std::string path = (folder / "world.map").string();
    map = good;
    map.lakes.push_back({.x = -3, .z = 4, .level = 50, .square_count = 2});
    expect(land::save_map(map, path.c_str()), "a map can be written");
    const std::optional<land::Map> back = land::load_map(path.c_str());
    expect(back && *back == map, "a map reads back as it was written");
    std::filesystem::remove(path);
    expect(!land::load_map(path.c_str()), "a file that is not there is not a map");
}

// The land that is made from a map.
// Where the water of a square of a map is.
world::Cell water(const land::Map& map, std::int32_t column, std::int32_t row) {
    const land::MapPlace place = land::get_water_place(map.seed, map.size, column, row);
    return {place.x, 0, place.z};
}

// A map with ridges 300 m high between its valleys.
land::Map hilly_map() {
    land::Map hilly = sound_map(8);
    for (std::size_t square = 0; square < hilly.heights.size(); ++square) {
        hilly.relief[square] = hilly.heights[square] > 0 ? 30 : 0;
    }
    return hilly;
}

void check_map_valleys() {
    const auto mapped_steps = [](const land::Map& map, std::int32_t column, std::int32_t row) {
        const std::size_t at =
            (static_cast<std::size_t>(row) * static_cast<std::size_t>(map.size)) +
            static_cast<std::size_t>(column);
        return map.heights[at] * world::kStepsPerMetre;
    };
    // Near enough: an eighth of a metre.
    constexpr std::int32_t kNear = world::kStepsPerMetre / 8;

    expect(!land::can_make_land(land::Map{}), "a map with no squares does not make land");

    const land::MapLand hills(hilly_map());
    const land::Map& map = hills.get_map();
    const auto height = [&](world::Cell at, std::int32_t block = 1) {
        return hills.get_height(at.x, at.z, block);
    };

    bool as_mapped = true;
    bool any_block = true;
    for (std::int32_t column = 0; column < map.size; ++column) {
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
    const land::MapPlace bend = hills.get_valley_bend(4, 5);
    const double first =
        std::hypot(static_cast<double>(bend.x - upper.x), static_cast<double>(bend.z - upper.z));
    const double second =
        std::hypot(static_cast<double>(lower.x - bend.x), static_cast<double>(lower.z - bend.z));
    const double at_bend =
        mapped_steps(map, 4, 5) -
        ((mapped_steps(map, 4, 5) - mapped_steps(map, 3, 5)) * first / (first + second));
    expect(bend.x == world::divide_down(upper.x, land::get_square_size(map)) *
                         land::get_square_size(map) &&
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
    const land::MapLand flat(sound_map(8));
    const world::Cell between((north.x + south.x) / 2, 0, (north.z + south.z) / 2);
    expect(std::abs(flat.get_height(between.x, between.z, 1) - mapped_steps(map, 4, 5)) <=
               2 * world::kStepsPerMetre,
           "with no relief the ground between two valleys at one height is level with them");
}

// The steep map of check_map_ground, with or without beds in its rock: with
// them, the top of the old rock is 3,000 m over each square's water, which
// is higher than any of the ground, and the beds go all the way down.
land::Map steep_map(bool beds) {
    land::Map steep = sound_map(8, 1024);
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

void check_map_ground() {
    const std::int32_t round = world::kWorldSectors * world::kSectorCells;
    // A map of squares 32 km across, with the highest ridges there can be
    // and a row each of ground that water cut, that ice cut and that was
    // laid down, over and over: so that every size of valley has some
    // height to it.
    const land::MapLand peaks(steep_map(false));
    const land::MapLand again(peaks.get_map());
    expect(peaks.count_smaller_sizes() == 5 && peaks.get_spacing(5) == 64,
           "the smallest valleys of a map's land are 32 m apart");
    const std::int32_t square = land::get_square_size(peaks.get_map());
    // Stretches of ground that cross the lines between squares and between
    // the cells of every lattice, on a slant.
    std::vector<world::Cell> places;
    for (const std::int32_t start : {0, 3, 7}) {
        const world::Cell corner = water(peaks.get_map(), 20 + start, 30 + start);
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
        const std::int32_t here = peaks.get_height(at.x, at.z, 1);
        heights.push_back(here);
        steepest = std::max({
            steepest,
            std::abs(peaks.get_height(at.x + 1, at.z, 1) - here),
            std::abs(peaks.get_height(at.x, at.z + 1, 1) - here),
        });
        tallest = std::max(tallest, here);
        lowest = std::min(lowest, here);
        same_round = same_round && peaks.get_height(at.x - round, at.z, 1) == here &&
                     peaks.get_height(at.x, at.z - round, 1) == here;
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
        same_again = same_again && again.get_height(at.x + 100'000, at.z, 16) ==
                                       peaks.get_height(at.x + 100'000, at.z, 16);
        same_again = same_again && again.get_height(at.x, at.z, 1) == heights[back - 1];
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
    for (const land::BedStack& stack : {land::kSmallBeds, land::kGreatBeds}) {
        std::int64_t before =
            land::compute_bedded_ground(stack, kSeed, -3000 * land::kBedMetre).height;
        // A quarter of a metre at a time, up through three kilometres of
        // rock.
        constexpr std::int64_t kStep = land::kBedMetre / 4;
        for (std::int64_t smooth = (-3000 * land::kBedMetre) + kStep; smooth < 0; smooth += kStep) {
            const land::BeddedGround found = land::compute_bedded_ground(stack, kSeed, smooth);
            rising = rising && found.height >= before;
            near_smooth = near_smooth && std::abs(found.height - smooth) <= stack.max_thickness;
            if (found.height - before > land::kBedMetre) {
                // A wall: as high as the hard bed that has just been come
                // up over is thick.
                walls += 1;
                walls_right =
                    walls_right && found.has_bed &&
                    std::abs((found.height - before) - found.bed_thickness) <= 2 * kStep &&
                    found.bed_thickness ==
                        land::get_bed_thickness(stack, kSeed, found.period - 1) &&
                    found.above_bed < kStep;
            }
            if (found.has_bed) {
                hard_under = hard_under && land::is_hard_rock(stack, kSeed, found.bed_bottom) &&
                             !land::is_hard_rock(stack, kSeed, found.bed_bottom - 1);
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
    constexpr land::Hollows kHollows = {
        .min_height = 3 * land::kBedMetre,
        .max_height = 12 * land::kBedMetre,
    };
    bool hollowed_right = true;
    bool still_rising = true;
    std::int32_t hollowed_walls = 0;
    for (const land::BedStack& stack : {land::kSmallBeds, land::kGreatBeds}) {
        constexpr std::int64_t kStep = land::kBedMetre / 4;
        std::int64_t before =
            land::compute_bedded_ground(stack, kSeed, -3000 * land::kBedMetre, kHollows).height;
        for (std::int64_t smooth = (-3000 * land::kBedMetre) + kStep; smooth < 0; smooth += kStep) {
            const land::BeddedGround found =
                land::compute_bedded_ground(stack, kSeed, smooth, kHollows);
            still_rising = still_rising && found.height >= before;
            if (found.height - before > land::kBedMetre) {
                hollowed_walls += 1;
                const std::int64_t floor = found.bed_bottom - found.hollow_height;
                hollowed_right = hollowed_right && found.has_bed &&
                                 found.hollow_height >= kHollows.min_height &&
                                 found.hollow_height <= kHollows.max_height && before <= floor &&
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
    const land::MapLand bedded(steep_map(true));
    const land::MapLand plain(steep_map(false));
    land::Map buried_map = steep_map(true);
    std::ranges::fill(buried_map.sediment, std::uint8_t{255});
    const land::MapLand buried(std::move(buried_map));
    const world::Cell corner = water(bedded.get_map(), 20, 30);
    const std::int32_t square = land::get_square_size(bedded.get_map());

    // Up a hillside, a cell at a time.
    std::int32_t highest_wall = 0;
    world::Cell wall = corner;
    bool smooth_same = true;
    bool no_walls_buried = true;
    for (std::int32_t step = 0; step < 6000; ++step) {
        const world::Cell at(corner.x + (square / 2) - 3000 + step, 0,
                             corner.z + (square / 3) + (step / 3));
        const land::MapLand::Ground here = bedded.get_ground(at.x, at.z, 1);
        const land::MapLand::Ground next = bedded.get_ground(at.x + 1, at.z, 1);
        smooth_same = smooth_same && here.smooth == plain.get_height(at.x, at.z, 1);
        no_walls_buried = no_walls_buried && buried.get_height(at.x, at.z, 1) == here.smooth;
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
        .center = wall,
        .map = &bedded,
        .reach = 192,
        .block_size = 2,
        .levels = 13,
        .holes = {},
    };
    const world::Cell from((world::divide_down(wall.x, 16) * 16) - 64, 0,
                           (world::divide_down(wall.z, 16) * 16) - 64);
    const std::vector<land::Column> columns = land::make_columns(land, from.x, from.z, 128, 128, 2);
    // A sheet of the same ground is the same columns, with how high the top
    // of the ground is at every corner, nothing hollowed out; and without
    // its hollows, every column of it is one layer that high.
    const land::LandSheet sheet = land::make_sheet(land, from.x, from.z, 128, 128, 2, true);
    const land::LandSheet plain_sheet = land::make_sheet(land, from.x, from.z, 128, 128, 2, false);
    bool same_columns =
        sheet.columns.size() == columns.size() && sheet.tops.size() == std::size_t{65} * 65;
    bool one_layer = plain_sheet.tops == sheet.tops;
    for (std::size_t index = 0; index < columns.size() && same_columns; ++index) {
        same_columns = sheet.columns[index].layers.size() == columns[index].layers.size();
        const land::Column& plain_column = plain_sheet.columns[index];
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
    const land::Hollows hollows{
        .min_height = 2 * land::kBedMetre,
        .max_height = 8 * land::kBedMetre,
    };
    const land::Bedding both{.seed = kSeed, .hollows = hollows, .has_small_beds = true};
    const land::Bedding great{.seed = kSeed, .hollows = hollows, .has_small_beds = false};
    constexpr std::int64_t kFrom = -3000 * land::kBedMetre;
    constexpr std::int64_t kTo = -200 * land::kBedMetre;

    // Up through the rock, half a metre at a time.
    bool rising = true;
    bool own_ground = true;
    land::Terrace before = land::find_terrace(both, kFrom);
    for (std::int64_t smooth = kFrom; smooth < kTo; smooth += land::kBedMetre / 2) {
        const land::Terrace on = land::find_terrace(both, smooth);
        rising = rising && on >= before;
        before = on;
        const land::BeddedGround first =
            land::compute_bedded_ground(land::kGreatBeds, kSeed, smooth, hollows);
        const land::BeddedGround second =
            land::compute_bedded_ground(land::kSmallBeds, kSeed, first.height, hollows);
        own_ground = own_ground && land::get_terrace_height(both, on, smooth) == second.height &&
                     land::get_terrace_height(great, land::find_terrace(great, smooth), smooth) ==
                         first.height;
    }
    expect(rising, "going up, the smooth ground goes from each terrace to one that is more");
    expect(own_ground, "the ground of the terrace a place is on is the ground the beds make "
                       "there: the great beds, and the small beds in what they leave");

    const std::vector<land::BedEdge> edges = land::find_bed_edges(both, kFrom, kTo);
    bool changes = true;
    bool in_order = true;
    bool well_made = true;
    std::int32_t walls = 0;
    std::int32_t bends = 0;
    std::vector<std::int64_t> great_at;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const land::BedEdge& edge = edges[i];
        changes = changes && land::find_terrace(both, edge.height - 1) == edge.below &&
                  land::find_terrace(both, edge.height) == edge.above && edge.below < edge.above;
        in_order =
            in_order &&
            (i == 0 || (edges[i - 1].above == edge.below && edges[i - 1].height < edge.height));
        // The wall is as high as the ground jumps there, give or take what
        // the ground rises in one part of a metre; and the bottom of its bed
        // is somewhere up it.
        const std::int64_t jump = land::get_terrace_height(both, edge.above, edge.height) -
                                  land::get_terrace_height(both, edge.below, edge.height - 1);
        well_made = well_made && edge.foot <= edge.roof && edge.roof <= edge.top &&
                    std::abs((edge.top - edge.foot) - jump) <= 4;
        walls += edge.top > edge.foot ? 1 : 0;
        bends += edge.top == edge.foot ? 1 : 0;
        if (edge.is_great) {
            great_at.push_back(edge.height);
        }
    }
    expect(edges.size() > 30 && changes,
           "an edge is at the lowest the smooth ground is on the terrace above it");
    expect(in_order && edges.front().below == land::find_terrace(both, kFrom) &&
               edges.back().above == land::find_terrace(both, kTo),
           "the edges between two heights are every one of them, lowest first");
    expect(well_made, "the wall at an edge is as high as the ground jumps there");
    expect(walls > 10 && bends > 3,
           "an edge with a hard bed is a wall, and one with none is only a bend in the ground");

    bool between = true;
    for (std::int64_t smooth = kFrom; smooth < kTo; smooth += 7 * land::kBedMetre) {
        const land::Terrace on = land::find_terrace(both, smooth);
        const land::BedEdge under = land::find_edge_below(both, smooth);
        const land::BedEdge over = land::find_edge_above(both, smooth);
        between = between && under.height <= smooth && smooth < over.height && under.above == on &&
                  over.below == on;
    }
    expect(between, "a place on a terrace is between the edge under the terrace and the edge "
                    "over it");

    std::vector<std::int64_t> alone_at;
    for (const land::BedEdge& edge : land::find_bed_edges(great, kFrom, kTo)) {
        alone_at.push_back(edge.height);
    }
    expect(great_at.size() > 2 && great_at == alone_at,
           "the walls of the great beds stand where they do whether or not the small beds are "
           "there");
}

// A stretch of a map's land in blocks of one size, to cut the squares of.
struct CutField {
    const land::MapLand* land = nullptr;
    std::int32_t block = 0;
    std::int32_t across = 0;
    land::LandSheet sheet;

    CutField(const land::MapLand& map, world::Cell corner, std::int32_t blocks, std::int32_t size)
        : land(&map), block(size), across(blocks),
          sheet(land::make_corner_sheet(map, corner.x - size, corner.z - size, (blocks + 2) * size,
                                        (blocks + 2) * size, size)) {}

    [[nodiscard]] const land::MapLand::Ground& ground(std::int32_t i, std::int32_t j) const {
        return sheet
            .grounds[(static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(across + 3)) +
                     static_cast<std::size_t>(j + 1)];
    }

    [[nodiscard]] land::LandSquare square(std::int32_t i, std::int32_t j) const {
        land::LandSquare made{.corners = {}, .rise = {}, .block_size = block};
        for (std::size_t corner = 0; corner < 4; ++corner) {
            const std::int32_t at_i = i + static_cast<std::int32_t>(corner % 2);
            const std::int32_t at_j = j + static_cast<std::int32_t>(corner / 2);
            made.corners.at(corner) = &ground(at_i, at_j);
            made.rise.at(corner) =
                land::compute_bed_rise(ground(at_i - 1, at_j), ground(at_i + 1, at_j),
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
Heights corners_along(const land::LandSquare& square, std::int32_t far, Edge side) {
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
    const land::LandSquare square = field.square(i, j);
    if (!land::should_cut(square, hollows)) {
        return corners_along(square, field.steps(), side);
    }
    Heights found;
    for (const land::CutPart& part : land::cut_square(*field.land, square, hollows).parts) {
        for (const land::CutNode& node : part.nodes) {
            const std::optional<std::int32_t> at = along(side, field.steps(), node.x, node.z);
            if (!at) {
                continue;
            }
            found.emplace(*at, node.top);
            found.emplace(*at, part.has_hollow ? node.floor : node.top);
            found.emplace(*at, part.has_hollow ? node.roof : node.top);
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
bool meets_on_lines(const land::CutSquare& cut) {
    // How high the ground below each edge is at each place on its line.
    std::map<std::array<std::int32_t, 3>, std::int32_t> below;
    for (const land::CutPart& part : cut.parts) {
        for (const land::CutNode& node : part.nodes) {
            if (node.edge >= 0 &&
                cut.edges[static_cast<std::size_t>(node.edge)].below == part.terrace) {
                below[{node.edge, node.x, node.z}] = node.top;
            }
        }
    }
    bool meet = true;
    for (const land::CutPart& part : cut.parts) {
        for (const land::CutNode& node : part.nodes) {
            const auto under = below.find({node.edge, node.x, node.z});
            if (node.edge < 0 || under == below.end() ||
                cut.edges[static_cast<std::size_t>(node.edge)].above != part.terrace) {
                continue;
            }
            const land::BedEdge& edge = cut.edges[static_cast<std::size_t>(node.edge)];
            meet = meet && node.top >= under->second &&
                   (edge.top != edge.foot || node.top == under->second) &&
                   (!part.has_hollow || node.floor == under->second);
        }
    }
    return meet;
}

// Whether a place on a side of a square, on the line of an edge, is where
// the smooth ground of the beds passes the height of the edge, going evenly
// from one corner of the side to the other: within a step of there.
bool where_ground_passes(const land::LandSquare& square, std::int64_t far, Edge side,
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
bool lines_where_ground_passes(const CutField& field, const land::LandSquare& square,
                               const land::CutSquare& cut) {
    bool placed = true;
    for (const land::CutPart& part : cut.parts) {
        for (const land::CutNode& node : part.nodes) {
            for (const Edge side : {Edge::West, Edge::East, Edge::North, Edge::South}) {
                const std::optional<std::int32_t> at = along(side, field.steps(), node.x, node.z);
                // Not the corners of the square, which are on two sides.
                if (node.edge >= 0 && at && *at != 0 && *at != field.steps()) {
                    placed = placed && where_ground_passes(
                                           square, field.steps(), side, *at,
                                           cut.edges[static_cast<std::size_t>(node.edge)].height);
                }
            }
        }
    }
    return placed;
}

void look_at_cut(const CutField& field, std::int32_t i, std::int32_t j, bool hollows,
                 CutsFound& found) {
    const land::LandSquare square = field.square(i, j);
    if (!land::should_cut(square, hollows)) {
        return;
    }
    found.cut += 1;
    const land::CutSquare cut = land::cut_square(*field.land, square, hollows);
    const std::int64_t far = field.steps();
    // Its parts cover it once over.
    std::int64_t twice = 0;
    for (const land::CutPart& part : cut.parts) {
        for (std::size_t k = 0; k < part.nodes.size(); ++k) {
            const land::CutNode& here = part.nodes[k];
            const land::CutNode& next = part.nodes[(k + 1) % part.nodes.size()];
            twice += (std::int64_t{here.x} * next.z) - (std::int64_t{next.x} * here.z);
            found.hollows_right =
                found.hollows_right &&
                (!part.has_hollow || (here.floor <= here.roof && here.roof <= here.top));
        }
        found.hollows += part.has_hollow ? 1 : 0;
    }
    found.covered = found.covered && std::abs(twice) == 2 * far * far;
    found.lines_meet = found.lines_meet && meets_on_lines(cut);
    found.lines_placed = found.lines_placed && lines_where_ground_passes(field, square, cut);
    const bool full = std::ranges::all_of(
        square.corners, [](const land::MapLand::Ground* at) { return at->bed_strength >= 65536; });
    for (const land::CutWall& wall : cut.walls) {
        found.walls += wall.edge >= 0 ? 1 : 0;
        found.backs += wall.edge < 0 ? 1 : 0;
        if (wall.edge < 0 || !full) {
            continue;
        }
        // Where the beds show in full, a wall is as high as its bed says:
        // all of it, or as much of it as is over the hollow.
        const land::BedEdge& edge = cut.edges[static_cast<std::size_t>(wall.edge)];
        const std::int64_t scale = field.land->get_map().bed_scale;
        const auto whole = static_cast<std::int32_t>(((edge.top - edge.foot) * scale) / 65536);
        const auto over = static_cast<std::int32_t>(((edge.top - edge.roof) * scale) / 65536);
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
    const land::LandSquare square = field.square(i, j);
    if (!land::should_cut(square, false)) {
        return true;
    }
    const land::CutSquare cut = land::cut_square(*field.land, square, false);
    land::SquareWalls walls(*field.land, square);
    bool kept = true;
    for (const land::CutPart& part : cut.parts) {
        for (const land::CutNode& node : part.nodes) {
            land::CutPlace found = walls.find_nearest(node.x, node.z, part.terrace);
            if (node.edge >= 0) {
                const land::BedEdge& edge = cut.edges[static_cast<std::size_t>(node.edge)];
                found = walls.find_nearest(node.x, node.z, edge, edge.above == part.terrace);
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
bool both_agree(land::SquareWalls& west, land::SquareWalls& east, std::int32_t far,
                const land::CutSquare& cut, std::int32_t across, std::int32_t down) {
    bool agree = true;
    for (const land::CutPart& part : cut.parts) {
        for (const land::CutNode& node : part.nodes) {
            if (node.x != across) {
                continue;
            }
            const land::CutPlace a = west.find_nearest(far, down + node.z, part.terrace);
            const land::CutPlace b = east.find_nearest(0, down + node.z, part.terrace);
            agree = agree && a.x == far && b.x == 0 && a.z == b.z && a.terrace == b.terrace;
            if (node.edge >= 0) {
                // On the line of a wall: its top and its foot belong at the
                // same place, which is on the same wall if the bigger square
                // has it.
                const land::BedEdge& edge = cut.edges[static_cast<std::size_t>(node.edge)];
                const land::CutPlace top = west.find_nearest(far, down + node.z, edge, true);
                const land::CutPlace foot = west.find_nearest(far, down + node.z, edge, false);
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
    const auto walls_of = [&](std::int32_t k, std::int32_t l) -> std::optional<land::SquareWalls> {
        const land::LandSquare square = coarse.square(k, l);
        if (!land::should_cut(square, false)) {
            return std::nullopt;
        }
        return std::make_optional<land::SquareWalls>(*coarse.land, square);
    };
    bool agree = true;
    // Each smaller square on the west of a line between two bigger ones.
    for (std::int32_t i = 1; i < fine.across - 1; i += 2) {
        for (std::int32_t j = 0; j < fine.across; ++j) {
            const land::LandSquare square = fine.square(i, j);
            std::optional<land::SquareWalls> west = walls_of(i / 2, j / 2);
            std::optional<land::SquareWalls> east = walls_of((i / 2) + 1, j / 2);
            if (land::should_cut(square, false) && west && east) {
                agree = agree && both_agree(*west, *east, coarse.steps(),
                                            land::cut_square(*fine.land, square, false),
                                            fine.steps(), (j % 2) * fine.steps());
            }
        }
    }
    return agree;
}

// Up a hillside of a map to the highest wall on it.
world::Cell highest_wall(const land::MapLand& land) {
    const world::Cell corner = water(land.get_map(), 20, 30);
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

void check_land_cut() {
    const land::MapLand bedded(steep_map(true));
    const world::Cell wall = highest_wall(bedded);
    constexpr std::int32_t kBlocks = 48;
    const world::Cell from((world::divide_down(wall.x, 64) * 64) - 96, 0,
                           (world::divide_down(wall.z, 64) * 64) - 96);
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
        const world::Cell place((world::divide_down(wall.x, 1024) * 1024) + (at * 1024), 0,
                                (world::divide_down(wall.z, 1024) * 1024) - (at * 2048));
        const land::MapLand::Ground fine = bedded.get_ground(place.x, place.z, 4);
        for (const std::int32_t block : {16, 64, 256, 1024}) {
            const land::MapLand::Ground coarse = bedded.get_ground(place.x, place.z, block);
            same_lines = same_lines && coarse.has_beds && coarse.bed_smooth == fine.bed_smooth &&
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
FacesFound look_at_faces(const world::Land& land, const land::LandFaces& faces,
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
    const world::Position from = world::make_position(faces.from);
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
            !land::is_in_ground(land, land.center, world::add_offset(from, middle + (out * 0.03F)));
        const bool ground_behind =
            land::is_in_ground(land, land.center, world::add_offset(from, middle - (out * 0.03F)));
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
    const land::MapLand bedded(steep_map(true));
    const world::Cell wall = highest_wall(bedded);
    const world::Land land = {
        .center = wall,
        .map = &bedded,
        .reach = 768,
        .block_size = 4,
        .levels = 11,
        .holes = {},
    };
    constexpr std::int32_t kAcross = 192;
    const world::Cell from((world::divide_down(wall.x, 64) * 64) - 96, 0,
                           (world::divide_down(wall.z, 64) * 64) - 96);
    const land::LandFaces faces = land::make_ground_faces(land, from.x, from.z, kAcross, kAcross);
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
    const world::Position corner = world::make_position(faces.from);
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
            static_cast<float>(land::get_ground_height(land, world::add_offset(corner, middle))) /
            static_cast<float>(world::kStepsPerMetre);
        const float top = above_sea - (static_cast<float>(faces.from.y) * world::kCellSize);
        tops_right = tops_right && top >= middle.y - 0.02F;
    }
    expect(tops_right, "the top of the ground over a place is no lower than any of the surface "
                       "there");
    const world::Land made_up = {
        .center = world::Cell(0, 0, 0),
        .map = nullptr,
        .reach = 768,
        .block_size = 4,
        .levels = 11,
        .holes = {},
    };
    expect(land::make_ground_faces(made_up, 0, 0, 32, 32).triangles.empty() &&
               !land::make_ground_pieces(made_up, 0, 0, 32, 32).empty(),
           "the made-up land is stood on by its pieces and has no surface");
}

void check_map_level() {
    const land::MapLand hills(hilly_map());
    const land::Map& map = hills.get_map();
    const world::Land land = {
        .center = world::Cell(0, 0, 0),
        .map = &hills,
        .reach = 192,
        .block_size = 4,
        .levels = 13,
        .holes = {},
    };
    const world::Cell sea = water(map, kSeaColumn, 5);
    const world::Cell sea_block(world::divide_down(sea.x, 4) * 4, 0,
                                world::divide_down(sea.z, 4) * 4);
    const land::Column under = land::make_column(land, sea_block.x, sea_block.z, 4);
    expect(under.layers.size() == 1 && under.layers.front().surface == world::Surface::Water &&
               std::ranges::all_of(under.layers.front().tops,
                                   [](std::int32_t top) { return top == 0; }),
           "where a map is under the sea the ground is water, level with the sea");
    const world::Cell hill = water(map, kSeaColumn + 1, 5);
    const world::Cell hill_block(world::divide_down(hill.x, 32) * 32, 0,
                                 world::divide_down(hill.z, 32) * 32);
    expect(land::make_column(land, hill_block.x, hill_block.z, 4).layers.front().surface ==
               world::Surface::Grass,
           "low ground on a map is grass");

    const world::Level level = land::make_map_level(hills, hill_block, 768, 4, 11);
    const world::Land mapped = level.land.value_or(world::Land{});
    expect(mapped.map == &hills && level.pieces.empty(),
           "a level in the land of a map has that land and no pieces of its own");
    expect(land::is_in_ground(mapped, hill_block,
                              world::add_offset(level.start, {0.0F, -1.0F, 0.0F})) &&
               !land::is_in_ground(mapped, hill_block,
                                   world::add_offset(level.start, {0.0F, 1.0F, 0.0F})),
           "a level in the land of a map starts on its ground");
    const land::LandFaces faces = land::make_ground_faces(mapped, hill_block.x, hill_block.z,
                                                          world::kChunkCells, world::kChunkCells);
    const std::size_t blocks = world::kChunkCells / 4;
    expect(land::make_ground_pieces(mapped, hill_block.x, hill_block.z, world::kChunkCells,
                                    world::kChunkCells)
                   .empty() &&
               faces.triangles.size() >= 4 * blocks * blocks,
           "a chunk of a map's ground is no pieces but a surface, of four triangles or more for "
           "each block");
}

// The ground of a land at a cell's corner, in steps.
std::int32_t ground_at(const world::Land& land, std::int32_t x, std::int32_t z) {
    return land::get_ground_height(land, world::make_position({x, 0, z}));
}

// Holes in the surface of a map's land: none of the surface of a square
// that is wholly in one, and nothing there is in the ground.
void check_land_holes() {
    const land::MapLand hills(hilly_map());
    const world::Cell hill = water(hills.get_map(), kSeaColumn + 1, 5);
    world::Land land = {
        .center = {world::divide_down(hill.x, 64) * 64, 0, world::divide_down(hill.z, 64) * 64},
        .map = &hills,
        .reach = 768,
        .block_size = 4,
        .levels = 11,
        .holes = {},
    };
    const Cell corner = land.center;
    const land::LandFaces whole =
        land::make_ground_faces(land, corner.x, corner.z, world::kChunkCells, world::kChunkCells);
    // Eight blocks: two across, four along, from a corner of blocks of 4 m.
    const world::Box hole = {.low = corner + Cell(8, 0, 16), .size = {8, 1, 16}};
    land.holes.push_back(hole);
    const land::LandFaces holed =
        land::make_ground_faces(land, corner.x, corner.z, world::kChunkCells, world::kChunkCells);
    const auto in_hole = [&](const std::array<Vec3, 3>& triangle) {
        const Vec3 middle = (triangle[0] + triangle[1] + triangle[2]) * (1.0F / 3.0F);
        const Vec3 low = world::convert_to_metres(hole.low - corner);
        const Vec3 high = world::convert_to_metres(hole.low + hole.size - corner);
        return middle.x > low.x && middle.x < high.x && middle.z > low.z && middle.z < high.z;
    };
    expect(std::ranges::none_of(holed.triangles, in_hole) &&
               std::ranges::count_if(whole.triangles, in_hole) > 0 &&
               whole.triangles.size() - holed.triangles.size() ==
                   static_cast<std::size_t>(std::ranges::count_if(whole.triangles, in_hole)),
           "the surface of a map's ground has nothing over a hole in it, and all else as it was");
    const auto under = [&](Cell at) {
        const float top = static_cast<float>(ground_at(land, at.x, at.z)) /
                          static_cast<float>(world::kStepsPerMetre);
        return world::add_offset(world::make_position({at.x, 0, at.z}), {0.25F, top - 1.0F, 0.25F});
    };
    expect(!land::is_in_ground(land, corner, under(hole.low + Cell(2, 0, 2))) &&
               land::is_in_ground(land, corner, under(hole.low + Cell(-2, 0, 2))) &&
               land::is_in_ground(land, corner, under(hole.low + Cell(2, 0, -2))),
           "nothing in a hole is in the ground, and beside it the ground is as it was");
    expect(land::is_in_hole(land, hole.low.x, hole.low.z, 4) &&
               !land::is_in_hole(land, hole.low.x - 4, hole.low.z, 4) &&
               !land::is_in_hole(land, hole.low.x, hole.low.z, 32),
           "a block is in a hole only if all of it is");
}

// Room found on the land: as big, as level and as far off as was wanted, and
// clear of what is there.
void check_finding() {
    const land::MapLand hills(hilly_map());
    const world::Cell hill = water(hills.get_map(), kSeaColumn + 1, 5);
    const world::Level level = land::make_map_level(hills, hill, 768, 4, 11);
    const world::Land land = level.land.value_or(world::Land{});
    const places::RoomQuery wanted{
        .from = hill,
        .min_distance = 400,
        .max_distance = 1000,
        .size = {60, 0, 40},
        .max_unevenness = 30 * world::kStepsPerMetre,
    };
    const std::vector<places::Room> rooms = places::find_rooms(land, wanted, {});
    bool good = !rooms.empty();
    std::int32_t last = 0;
    for (const places::Room& room : rooms) {
        const Cell middle = room.area.low + Cell(30, 0, 20) - hill;
        const double off = std::hypot(middle.x, middle.z);
        const std::int32_t uneven = room.highest - room.lowest;
        const std::int32_t corner = ground_at(land, room.area.low.x, room.area.low.z);
        good = good && room.area.size == wanted.size && room.area.low.x % 8 == 0 &&
               room.area.low.z % 8 == 0 && off > 380.0 && off < 1020.0 && uneven >= last &&
               uneven <= wanted.max_unevenness && corner >= room.lowest && corner <= room.highest;
        last = uneven;
    }
    expect(good, "room found on the land is as big, as far off and as level as was wanted, the "
                 "levelest first");
    if (rooms.empty()) {
        return;
    }
    // Something where the first was: nothing is found within 8 m of it, and
    // what is clear of it is found all the same.
    const world::Box there = rooms.front().area;
    const std::vector<places::Room> clear = places::find_rooms(land, wanted, {there});
    const bool apart = std::ranges::all_of(clear, [&](const places::Room& room) {
        const Cell low = room.area.low - there.low;
        return std::abs(low.x) >= there.size.x + 16 || std::abs(low.z) >= there.size.z + 16;
    });
    places::RoomQuery flat = wanted;
    flat.max_unevenness = -1;
    expect(apart && !clear.empty() && clear.size() < rooms.size() &&
               places::find_rooms(land, flat, {}).empty(),
           "and is clear of what is there, and none is found where none will do");
}

// What has to be so of a site in the land: see places/site.h.
bool site_is_sound(const world::Land& land, const places::Site& site) {
    const dungeon::Cutting& cutting = site.cutting;
    const world::Box air = dungeon::get_cutting_air(site.envelope, cutting);
    const Cell mouth = world::get_cell(dungeon::get_entrance(site.envelope));
    const std::int32_t envelope_top = site.envelope.low.y + site.envelope.size.y;
    bool good = cutting.length % dungeon::kCuttingStep == 0 &&
                cutting.length >= 2 * (cutting.ramp_top - mouth.y) && cutting.ramp_top > mouth.y &&
                cutting.wall_tops.size() * dungeon::kCuttingStep ==
                    static_cast<std::size_t>(cutting.length) &&
                air.low.x % 8 == 0 && air.low.z % 8 == 0 && air.size.z % 8 == 0;
    const auto cells_over = [&](std::int32_t x, std::int32_t z) {
        return world::divide_down(ground_at(land, x, z), world::kStepsPerCell);
    };
    // Ground over all of the envelope.
    for (std::int32_t x = 0; x <= site.envelope.size.x; x += 8) {
        for (std::int32_t z = 0; z <= site.envelope.size.z; z += 8) {
            good =
                good && cells_over(site.envelope.low.x + x, site.envelope.low.z + z) > envelope_top;
        }
    }
    // The ramp's top no lower than the ground across the west end, and each
    // length of wall over the ground beside it.
    for (std::int32_t z = air.low.z; z <= air.low.z + air.size.z; z += 2) {
        good = good && cutting.ramp_top * world::kStepsPerCell >= ground_at(land, air.low.x, z);
    }
    for (std::size_t length = 0; length < cutting.wall_tops.size(); ++length) {
        const std::int32_t from =
            air.low.x + (static_cast<std::int32_t>(length) * dungeon::kCuttingStep);
        for (std::int32_t x = from; x <= from + dungeon::kCuttingStep; x += 2) {
            for (std::int32_t z = air.low.z - 4; z <= air.low.z + air.size.z + 4; z += 2) {
                good = good && cutting.wall_tops.at(length) > cells_over(x, z);
            }
        }
    }
    // The tower stands in the ground and over it; the way out leads to the
    // top of a block of stone that does too.
    const world::Box& base = site.tower.front();
    good = good && site.tower.size() == 3 && base.low.y < cells_over(base.low.x, base.low.z) &&
           site.tower.back().low.y > cells_over(base.low.x, base.low.z) + 40 &&
           cutting.plinth_bottom < cells_over(cutting.exit.x, cutting.exit.z) &&
           cutting.exit.y > cells_over(cutting.exit.x, cutting.exit.z);
    return good;
}

// A map made level: the same height everywhere, at every size of block,
// with no beds, and still land.
void check_level_map() {
    const land::Map level = land::flatten(hilly_map(), 100);
    const land::MapLand land(level);
    bool flat = land::can_make_land(level) && level.rivers.empty() && level.lakes.empty();
    for (const std::int32_t block : {1, 4, 64, 4096}) {
        for (const std::int32_t at : {-100'000, 0, 777, 5'000'000}) {
            const land::MapLand::Ground ground = land.get_ground(at, at / 3, block);
            flat = flat && ground.top == 100 * world::kStepsPerMetre && !ground.has_beds &&
                   land.get_height(at, -at, block) == 100 * world::kStepsPerMetre;
        }
    }
    expect(flat, "a map made level is land the same height everywhere, with no beds");
}

// How far off sites are looked for, in cells, as the planner has it.
constexpr std::int32_t kNearest = 800;
constexpr std::int32_t kFurthest = 1100;

// A site, the way there on foot, and for how long it would be noticed.
struct SiteAndWay {
    places::Site site;
    std::vector<world::Position> way;
    float noticed = 0.0F;
};

// A site looked for from a place, by what players remember, clear of what
// is taken: of the spots there are, the one that would be noticed least, if
// for more than ten seconds, and of those that would not be, the first.
std::optional<SiteAndWay> site_from(const world::Land& land, world::Cell from,
                                    places::Viewpoints remembered,
                                    std::vector<world::Box> taken = {}) {
    const places::SpotSearch search{
        .land = land,
        .kinds = {places::find_kind("dungeon")},
        .from = from,
        .min_distance = kNearest,
        .max_distance = kFurthest,
        .occupied = std::move(taken),
        .viewpoints = std::move(remembered),
    };
    std::vector<places::Spot> spots = search.find_spots();
    std::ranges::stable_sort(
        spots, {}, [](const places::Spot& spot) { return std::max(spot.noticed_seconds, 10.0F); });
    for (const places::Spot& spot : spots) {
        const std::optional<places::Site> site = places::make_site(land, spot.room);
        if (!site) {
            continue;
        }
        if (std::optional<std::vector<world::Position>> way =
                places::find_way_to_site(land, from, *site, {})) {
            return SiteAndWay{
                .site = *site,
                .way = std::move(*way),
                .noticed = spot.noticed_seconds,
            };
        }
    }
    return std::nullopt;
}

// A site found from a place in level land, which sites are put on until
// land is made for them, and the land it is in. Found once, for every
// check that needs one.
struct Found {
    world::Land land;
    world::Cell from;
    std::optional<SiteAndWay> site;
    world::Position start;
};

const Found& site_found() {
    static const land::MapLand level_land(land::flatten(hilly_map(), 100));
    static const Found found = [] {
        const world::Cell from = water(level_land.get_map(), kSeaColumn + 1, 5);
        const world::Level level = land::make_map_level(level_land, from, 768, 4, 11);
        Found made{
            .land = level.land.value_or(world::Land{}),
            .from = from,
            .site = {},
            .start = level.start,
        };
        made.site = site_from(made.land, from, {});
        return made;
    }();
    return found;
}

void check_sites() {
    const Found& found = site_found();
    const world::Land& land = found.land;
    expect(found.site.has_value(), "a site that can be walked to is found from a place in level "
                                   "land");
    if (!found.site) {
        return;
    }
    const places::Site& site = found.site->site;
    const std::optional<SiteAndWay> again = site_from(land, found.from, {});
    expect(again && again->site.envelope.low == site.envelope.low &&
               again->site.cutting.wall_tops == site.cutting.wall_tops &&
               again->way.size() == found.site->way.size(),
           "and the same site and way every time");
    expect(site_is_sound(land, site),
           "its envelope is under the ground, its cutting can be walked and its walls and tower "
           "stand over the ground");
    const Vec3 off = world::get_offset(world::make_position(found.from), site.cutting.approach);
    const float away = std::hypot(off.x, off.z);
    expect(away > 350.0F && away < 600.0F, "it is a few hundred metres off");

    // The way there is on the ground, outside what stands of the site over
    // it, and ends at the top of the cutting.
    const std::vector<world::Position>& way = found.site->way;
    bool on_ground = !way.empty();
    for (const world::Position& place : way) {
        const Cell cell = world::get_cell(place);
        const float ground = static_cast<float>(ground_at(land, cell.x, cell.z)) /
                             static_cast<float>(world::kStepsPerMetre);
        const float height = world::get_offset(world::make_position({cell.x, 0, cell.z}), place).y;
        on_ground = on_ground && std::abs(height - ground) < 0.01F;
        for (const world::Box& mark : places::get_site_obstacles(site)) {
            on_ground = on_ground && (cell.x <= mark.low.x || cell.x >= mark.low.x + mark.size.x ||
                                      cell.z <= mark.low.z || cell.z >= mark.low.z + mark.size.z);
        }
    }
    const Vec3 last = world::get_offset(way.back(), site.cutting.approach);
    expect(on_ground && std::hypot(last.x, last.z) < 0.01F,
           "the way to it is over the ground, round its cutting and tower, to the top of the "
           "cutting");

    // A dungeon under the land is the one its seed and envelope make in a
    // field; what it has outside its envelope is the cutting and the block
    // of stone the way out leads to, and no more.
    const std::uint64_t seed = places::make_site_seed(site);
    const dungeon::GeneratedDungeon made =
        dungeon::generate_dungeon(seed, site.envelope, site.cutting);
    const dungeon::GeneratedDungeon in_field = dungeon::generate_dungeon(seed, site.envelope);
    expect(made.plan == in_field.plan && made.room_names == in_field.room_names,
           "a dungeon under the land is the one its seed and envelope make in a field");
    const world::Box cut = dungeon::get_cutting_air(site.envelope, site.cutting);
    bool outside = true;
    for (const world::Piece& piece : made.level.pieces) {
        const world::Bounds bounds = world::get_bounds(piece);
        const Cell low = world::get_cell(bounds.low);
        const Cell high =
            world::get_cell(world::add_offset(bounds.low, bounds.size - Vec3(0.25F, 0.25F, 0.25F)));
        const auto within = [&](const world::Box& box, std::int32_t more) {
            return low.x >= box.low.x - more && low.z >= box.low.z - more &&
                   high.x < box.low.x + box.size.x + more && high.z < box.low.z + box.size.z + more;
        };
        const bool by_cutting = low.x >= cut.low.x && high.x < cut.low.x + cut.size.x + 4 &&
                                low.z >= cut.low.z - 4 && high.z < cut.low.z + cut.size.z + 4;
        const bool plinth = std::abs(low.x - site.cutting.exit.x) <= 2 &&
                            std::abs(low.z - site.cutting.exit.z) <= 2;
        outside = outside && (within(site.envelope, 0) || by_cutting || plinth);
    }
    expect(outside, "a dungeon under the land has nothing outside its envelope but its cutting "
                    "and the stone its way out leads to");

    // Cuttings that cannot be walked are refused.
    const auto refused = [&](const dungeon::Cutting& cutting) {
        try {
            static_cast<void>(dungeon::generate_dungeon(seed, site.envelope, cutting));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    dungeon::Cutting steep = site.cutting;
    steep.length -=
        dungeon::kCuttingStep * static_cast<std::int32_t>((steep.wall_tops.size() / 2) + 1);
    steep.wall_tops.resize(static_cast<std::size_t>(steep.length / dungeon::kCuttingStep));
    dungeon::Cutting unwalled = site.cutting;
    unwalled.wall_tops.pop_back();
    expect(refused(steep) && refused(unwalled) && !refused(site.cutting),
           "a cutting too steep to walk, or without a wall all along, is refused");
}

// Ways on foot over the land: round what is in the way, and none where
// there is no way through.
void check_ways_on_foot() {
    const land::MapLand hills(hilly_map());
    const world::Cell hill = water(hills.get_map(), kSeaColumn + 1, 5);
    const world::Level level = land::make_map_level(hills, hill, 768, 4, 11);
    const world::Land land = level.land.value_or(world::Land{});
    const Cell to = hill + Cell(80, 0, 0);
    const std::optional<std::vector<world::Position>> straight =
        land::find_path(land, hill, to, {}, 100);
    const auto length = [&](const std::vector<world::Position>& way) {
        float metres = 0.0F;
        world::Position at = world::make_position(hill);
        for (const world::Position& place : way) {
            const Vec3 step = world::get_offset(at, place);
            metres += std::hypot(step.x, step.z);
            at = place;
        }
        return metres;
    };
    expect(straight && length(*straight) < 41.0F,
           "a way on foot over open ground goes straight there");
    // A wall across the way, 20 m long.
    const world::Box wall = {.low = hill + Cell(36, 0, -20), .size = {8, 0, 40}};
    const std::optional<std::vector<world::Position>> round =
        land::find_path(land, hill, to, {wall}, 100);
    bool clear = round.has_value();
    for (const world::Position& place : round.value_or(std::vector<world::Position>{})) {
        const Cell cell = world::get_cell(place);
        clear = clear && (cell.x < wall.low.x || cell.x > wall.low.x + wall.size.x ||
                          cell.z < wall.low.z || cell.z > wall.low.z + wall.size.z);
    }
    expect(round && clear && length(*round) > 41.0F, "and round anything in the way");
    // Walled in all round, with a hole for the end itself.
    const world::Box pen = {.low = to - Cell(16, 0, 16), .size = {32, 0, 32}};
    expect(!land::find_path(land, hill, to, {pen}, 100),
           "and there is none to somewhere walled in");
}

// Whether two lists of pieces are the same pieces, in the same order.
bool same_pieces(const std::vector<world::Piece>& a, const std::vector<world::Piece>& b) {
    return std::ranges::equal(a, b, [](const world::Piece& x, const world::Piece& y) {
        return x.shape == y.shape && x.surface == y.surface && x.high_side == y.high_side &&
               x.position.sector == y.position.sector && x.position.offset == y.position.offset &&
               x.rotation == y.rotation && x.size == y.size && x.corner_heights == y.corner_heights;
    });
}

void check_kept(const places::PlacedSites& places, places::Player player);

// A stay on the ground, `seconds` long, `east` cells east of the middle of
// a site's tower.
places::Stay stay_by(const world::Land& land, const places::Site& site, std::int32_t east,
                     std::uint32_t seconds) {
    const world::Box& base = site.tower.front();
    const Cell at = {base.low.x + (base.size.x / 2) + east, 0, base.low.z + (base.size.z / 2)};
    const std::int32_t ground = land::get_ground_height(land, world::make_position(at)) /
                                (world::kStepsPerMetre / world::kCellsPerMetre);
    return {.at = {at.x, ground, at.z}, .arrival_seconds = 0, .seconds = seconds};
}

// Trails, and what would be noticed by them.
void check_trails() {
    places::Trail trail;
    const world::Position here = world::make_position({100, 10, 100});
    for (const float east : {0.0F, 5.0F, 10.0F}) {
        places::add_to_trail(trail, world::add_offset(here, {east, 0.0F, 0.0F}));
    }
    places::add_to_trail(trail, world::add_offset(here, {30.0F, 0.0F, 0.0F}));
    expect(trail.seconds_played == 4 && trail.stays.size() == 2 && trail.stays.at(0).seconds == 3 &&
               trail.stays.at(1).arrival_seconds == 3 && trail.stays.at(1).seconds == 1 &&
               trail.stays.at(1).at ==
                   world::get_cell(world::add_offset(here, {30.0F, 0.0F, 0.0F})),
           "a trail stays somewhere until the feet go twenty metres from it");

    const Found& found = site_found();
    if (!found.site) {
        return;
    }
    const world::Land& land = found.land;
    const places::Site& site = found.site->site;
    const auto seen_by = [&](const places::Stay& stay) {
        return places::Viewpoint{.at = stay.at, .seconds = static_cast<float>(stay.seconds)};
    };
    const world::Box& cap = site.tower.back();
    const Cell top = cap.low + Cell(cap.size.x / 2, cap.size.y, cap.size.z / 2);
    const auto by_tower = [&](const places::Viewpoints& remembered) {
        return places::get_noticed_seconds(land, remembered, top, places::kTowerHeight);
    };
    const auto noticed_for = [&](const places::Stay& stay) { return by_tower({seen_by(stay)}); };
    places::Stay under = stay_by(land, site, 30, 60);
    under.at.y -= 40;
    places::Stay far = stay_by(land, site, 30, 60);
    far.at.x += places::kMaxNoticeDistance;
    const places::Viewpoints two = {
        seen_by(stay_by(land, site, 30, 6)),
        seen_by(stay_by(land, site, 40, 6)),
    };
    expect(noticed_for(stay_by(land, site, 30, 10)) == 10.0F && noticed_for(under) == 0.0F &&
               noticed_for(far) == 0.0F && by_tower(two) == 12.0F,
           "a tower is noticed for as long as anyone was by it, and not from under the ground or "
           "from far off");

    // Something five metres high in its place, and the tower, from 500 m.
    const places::Stay off = stay_by(land, site, 1000, 60);
    const Cell roof = {top.x, top.y - places::kTowerHeight + 10, top.z};
    expect(noticed_for(off) == 60.0F &&
               places::get_noticed_seconds(land, {seen_by(off)}, roof, 10) == 0.0F &&
               places::get_noticed_seconds(land, {seen_by(stay_by(land, site, 400, 60))}, roof,
                                           10) == 60.0F,
           "something low is noticed only from nearer than a tower is");

    // Going to and fro over the same ground is remembered as one place, for
    // as long as it was in all.
    places::Trail to_and_fro;
    for (std::uint32_t time = 0; time < 40; ++time) {
        places::Stay stay = stay_by(land, site, 0, 1);
        stay.at.x = (world::divide_down(stay.at.x, 128) * 128) + (time % 2 == 0 ? 10 : 60);
        stay.arrival_seconds = time;
        to_and_fro.stays.push_back(stay);
    }
    to_and_fro.seconds_played = 40;
    places::Viewpoints once;
    places::add_viewpoints(once, to_and_fro, found.from, kFurthest * 2);
    expect(once.size() == 1 && std::abs(once.front().seconds - 40.0F) < 0.2F,
           "going to and fro over the same ground is remembered as one place");

    // Worth less the longer ago, forgotten after long enough, and only
    // what is near.
    places::Trail trail_by;
    trail_by.stays = {stay_by(land, site, 30, 60)};
    trail_by.seconds_played = 60 + (60 * 60);
    places::Viewpoints an_hour_ago;
    places::add_viewpoints(an_hour_ago, trail_by, found.from, kFurthest);
    places::Viewpoints not_near;
    places::add_viewpoints(not_near, trail_by, found.from, 10);
    places::Trail long_ago = trail_by;
    long_ago.seconds_played = 61 + (8 * 60 * 60);
    places::Viewpoints forgotten;
    places::add_viewpoints(forgotten, long_ago, found.from, kFurthest);
    expect(an_hour_ago.size() == 1 && std::abs(an_hour_ago.front().seconds - 30.0F) < 0.01F &&
               not_near.empty() && forgotten.empty(),
           "what was seen is worth half as much an hour on, and is forgotten in the end");

    // Whoever was by the tower that would have been found a moment does
    // not change where it is found. Whoever stood by it, or is there now,
    // has the least noticed found: on this land everything looked at can be
    // seen from there, so something is found all the same.
    const places::Viewpoints moment = {seen_by(stay_by(land, site, 30, 9))};
    const std::optional<SiteAndWay> same = site_from(land, found.from, moment);
    expect(same && same->site.envelope.low == site.envelope.low && same->noticed == 9.0F,
           "a site that would hardly be noticed is found as if nobody had been there");
    places::Viewpoints now = {seen_by(stay_by(land, site, 30, 60))};
    places::add_current_viewpoint(now, world::make_position(stay_by(land, site, 30, 0).at));
    const std::optional<SiteAndWay> least = site_from(land, found.from, now);
    expect(least && least->noticed <= by_tower(now),
           "and one that would be noticed is found if there is nothing else, the least noticed");
}

// The sites placed in the world, kept and read back, and a player's way
// through them.
void check_places() {
    const Found& found = site_found();
    const world::Land& land = found.land;
    const world::Cell hill = found.from;
    places::PlacedSites places;
    places::Player player;
    player.number = 7;
    player.start = found.start;
    const Cell about(2 * kFurthest, 0, 2 * kFurthest);
    for (int wanted = 0; wanted < 2; ++wanted) {
        if (const std::optional<SiteAndWay> next =
                site_from(land, hill, {}, places.get_areas(hill - about, hill + about))) {
            places.add({.site = next->site, .seed = places::make_site_seed(next->site)});
        }
    }
    expect(places.get_sites().size() == 2 && places.find(1) != nullptr && places.find(2) != nullptr,
           "a second site is found clear of the first, and they are numbered as they are placed");
    if (places.get_sites().size() < 2) {
        return;
    }
    const places::PlacedSite& first = *places.find(1);
    const places::PlacedSite& second = *places.find(2);
    const world::Box a = first.area;
    const world::Box b = second.area;
    expect(a.low.x + a.size.x <= b.low.x || b.low.x + b.size.x <= a.low.x ||
               a.low.z + a.size.z <= b.low.z || b.low.z + b.size.z <= a.low.z,
           "sites are placed apart");

    // What is placed of a site: its dungeon, the tower among its pieces, the
    // hole over its cutting, and its pieces in
    // groups, each once.
    const places::Site& site = first.placement.site;
    const dungeon::GeneratedDungeon made =
        dungeon::generate_dungeon(first.placement.seed, site.envelope, site.cutting);
    const world::Box cut = dungeon::get_cutting_air(site.envelope, site.cutting);
    // No two groups have the same id.
    std::size_t grouped = 0;
    std::set<std::uint64_t> group_ids;
    for (const places::PlacedSite* placed_site : {&first, &second}) {
        for (const places::PlacedSite::Group& group : placed_site->groups) {
            grouped += placed_site == &first ? group.pieces.size() : 0;
            group_ids.insert(group.id);
        }
    }
    expect(first.dungeon.pieces.size() == made.level.pieces.size() + 3 &&
               grouped == first.dungeon.pieces.size() && first.dungeon.portals.size() == 1 &&
               first.hole.low == cut.low && first.hole.size == cut.size &&
               group_ids.size() == first.groups.size() + second.groups.size(),
           "a placed site has its dungeon and tower, in groups, a hole over its cutting, and ids "
           "no other site has");

    // The same site as it is seen from outside: what the whole site has
    // outside its envelope, piece for piece, and nothing of the dungeon.
    const places::PlacedSite outside = places::make_placed_exterior(1, first.placement);
    const auto among_whole = [&](const world::Piece& piece) {
        return std::ranges::any_of(first.dungeon.pieces, [&](const world::Piece& each) {
            return each.shape == piece.shape && each.high_side == piece.high_side &&
                   world::get_cell(each.position) == world::get_cell(piece.position) &&
                   each.size.x == piece.size.x && each.size.y == piece.size.y &&
                   each.size.z == piece.size.z;
        });
    };
    const std::size_t walls = 2 * site.cutting.wall_tops.size();
    expect(!outside.is_complete && first.is_complete && outside.number == 1 &&
               outside.dungeon.pieces.size() >= walls + 3 + site.tower.size() &&
               outside.dungeon.pieces.size() <= walls + 4 + site.tower.size() &&
               outside.dungeon.pieces.size() < first.dungeon.pieces.size() &&
               std::ranges::all_of(outside.dungeon.pieces, among_whole) &&
               outside.dungeon.portals.empty() && outside.dungeon.objects.empty() &&
               outside.dungeon.spaces.size() == 1 && outside.dungeon.open_space_count == 1 &&
               outside.hole == first.hole && outside.area == first.area,
           "a site as it is seen from outside is its cutting, the block its way out leads to and "
           "its tower, as the whole site has them, with the same hole over its cutting");

    // What is near: all of a site over all of it, and nothing far off.
    const places::NearbyParts all =
        places.find_parts_in_area(first.area.low, first.area.low + first.area.size);
    std::size_t near_groups = 0;
    for (const places::PlacedSite::Group* group : all.groups) {
        near_groups += group->id >> 16U == 1 ? 1 : 0;
    }
    const places::NearbyParts none =
        places.find_parts_in_area(hill - Cell(20'000, 0, 20'000), hill - Cell(19'000, 0, 19'000));
    expect(near_groups == first.groups.size() && !all.portals.empty() && none.groups.empty() &&
               none.portals.empty(),
           "what is placed over a square is everything there and nothing else");

    // What a player has done of it, in any order, and each once.
    expect(places::add_entered_site(player, 2) && !places::add_entered_site(player, 2) &&
               places::add_finished_site(player, 1) && !places::add_finished_site(player, 1) &&
               player.sites_entered == std::vector<std::uint32_t>{2, 1} &&
               player.sites_finished == std::vector<std::uint32_t>{1},
           "a player has been to a site once they have gone into it, whichever it is, and one "
           "they have been through they have been to");
    // A trail kept with the player.
    places::add_to_trail(player.trail, world::make_position(site.cutting.exit));
    places::add_to_trail(player.trail, world::make_position(site.cutting.exit));

    check_kept(places, player);
}

// A thing kept as a record, as bytes, and read back from them.
template <typename T> std::optional<T> kept_and_read(const T& thing) {
    const std::optional<record::Value> value =
        record::read_cbor(record::write_cbor(record::make_value(thing)));
    T back;
    if (!value || !record::read_value(*value, back)) {
        return std::nullopt;
    }
    return back;
}

// Places and a player, kept and read back.
void check_kept(const places::PlacedSites& places, places::Player player) {
    places::PlacedSites back;
    bool same = true;
    for (const auto& [number, was] : places.get_sites()) {
        const std::optional<places::Placement> kept = kept_and_read(was.placement);
        same = same && kept.has_value();
        if (!same) {
            break;
        }
        const places::PlacedSite& is = back.add(*kept);
        same = was.placement.seed == is.placement.seed && was.number == is.number &&
               was.placement.site.envelope.low == is.placement.site.envelope.low &&
               was.placement.site.cutting.wall_tops == is.placement.site.cutting.wall_tops &&
               was.placement.site.cutting.approach.offset ==
                   is.placement.site.cutting.approach.offset &&
               was.placement.site.tower.size() == is.placement.site.tower.size() &&
               same_pieces(was.dungeon.pieces, is.dungeon.pieces) &&
               record::make_value(is.placement) == record::make_value(was.placement);
    }
    expect(same && !places.get_sites().empty(),
           "a site that has been placed reads back as it was kept, and makes the same dungeon");
    places::Placement not_a_site;
    const std::optional<record::Value> wrong_tower =
        record::read_text(R"({"site": {"tower": [1]}})");
    expect(!record::read_value(record::Value(std::uint64_t{1}), not_a_site) && wrong_tower &&
               !record::read_value(*wrong_tower, not_a_site),
           "and what is not a site as kept does not read as one");
    player.feet = world::add_offset(player.start, {0.25F, 0.0F, -0.125F});
    const std::optional<places::Player> again = kept_and_read(player);
    expect(again && again->number == 7 && again->sites_entered == player.sites_entered &&
               again->sites_finished == player.sites_finished && again->feet &&
               again->feet->offset == player.feet->offset &&
               again->trail.seconds_played == player.trail.seconds_played &&
               again->trail.stays.size() == player.trail.stays.size() &&
               !player.trail.stays.empty() &&
               again->trail.stays.back().at == player.trail.stays.back().at &&
               again->trail.stays.back().seconds == player.trail.stays.back().seconds &&
               places::is_valid(*again) && record::make_value(*again) == record::make_value(player),
           "a player reads back as they were kept, trail and all");
    places::Player unsound = player;
    unsound.sites_finished.push_back(3);
    places::Player overlong = player;
    overlong.trail.stays.back().seconds = overlong.trail.seconds_played + 1;
    expect(!places::is_valid(unsound) && !places::is_valid(overlong),
           "a player who has been through what they have not gone into, or a stay longer than they "
           "have played, is "
           "not a sound one");
}

} // namespace

int main() {
    return check::guarded([] {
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
        check_plans();
        check_made_plans();
        check_room_pieces();
        check_portals();
        check_made_dungeons();
        check_map();
        check_map_valleys();
        check_map_ground();
        check_beds();
        check_map_beds();
        check_terraces();
        check_land_cut();
        check_stood_on();
        check_map_level();
        check_land_holes();
        check_level_map();
        check_finding();
        check_sites();
        check_trails();
        check_ways_on_foot();
        check_places();
        return check::summary("ersatsz-worldcheck");
    });
}
