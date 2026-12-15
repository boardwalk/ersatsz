#pragma once

#include "world/dungeon.h"
#include "world/plan.h"
#include "world/position.h"
#include "world/room_pieces.h"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

// A dungeon made by rule from a seed: a plan (world/plan.h) fitted into
// rock, its rooms pieces written by hand (world/room_pieces.h).
//
// A dungeon is made in an envelope: a box of the world that is its own, and
// that whoever puts dungeons in the world gives it. The envelope is divided
// into a lattice of columns 20 m square and floors 4 m apart, as many as go
// into it, and no room or passage of the dungeon is outside it. What is
// outside does not depend on the seed at all, only on the envelope: where
// the way in comes through its west face, which is the middle column's
// middle, on the third floor from the top; and here, where there is no land
// yet to put a dungeon under, the rock all round, the field over it, the
// trench that leads down from the field to the way in, and the slab on the
// field that the way out leads to. So a dungeon can be given its place, and
// everything round it made, before it is known what is in it; and two
// dungeons whose envelopes share no space share none.
//
// Each room of the plan is a piece, chosen by chance from those that have
// doorways enough for the room's ways, that take a drop if one comes to the
// room, and that are right for a start or a goal. A piece takes up a block
// of the lattice, and may be turned. Rooms are put down one after another,
// each with one of its doorways facing a doorway of a room it is joined to,
// across the gap between their columns, on the same floor or a floor up or
// down. Then the ways that close a loop are led from a doorway of one room
// to a doorway of the other, by passages with bends that go round, over or
// under whatever is in between. A column may have one thing over another:
// what each takes is some floors of its columns, and nothing else may have
// those.
//
// A way runs along the lines through the middles of columns. Where the
// floors at its two ends differ there is a ramp, and where a way is a drop
// it comes out 4 m up the wall of the room it leads to, which is higher than
// can be jumped, at a doorway of a room that is high enough to take it. A
// way with a lock has a door across its passage where it leaves its first
// room, and its key lies in the room the plan says, where that room's piece
// says keys lie.
//
// Fitting is done by chance and tried again until it works. The bigger the
// envelope, the more rooms a plan is grown to. A plan that will not fit
// after enough tries is given up for another that may have fewer rooms,
// since an envelope of an awkward shape holds fewer than its size suggests;
// and at the last for the smallest plan.
//
// The rock is in two parts, so that what is outside the envelope can be
// made before the dungeon is: a shell round the envelope, which only the
// trench is cut out of and which is the same pieces whatever the seed, and
// the rock inside the envelope, which the dungeon is cut out of.
//
// The goal has a slab of gold in it, which is the way out: a portal, that
// puts whoever steps onto it on the slab out on the field. So nobody has to
// walk back, and to have come out by it is to have done the dungeon.
namespace world {

struct MadeDungeon {
    Dungeon dungeon;
    // What it was made from, and which piece each room of that is.
    Plan plan;
    std::vector<std::string_view> pieces;
    // How many layouts were tried before one fitted.
    std::uint32_t tries = 0;
    // Each drop: where to stand at the top of it, and in the room at the
    // bottom. For checking that none can be climbed.
    std::vector<std::array<Position, 2>> drops;
    // Each door, in the order of the dungeon's locks: where to stand in the
    // room it is at, and beyond it. For checking that none can be passed
    // without its key.
    std::vector<std::array<Position, 2>> doors;
};

// The envelope a dungeon is made in when nobody has another in mind: four
// columns each way and eight floors, with its lowest north-west corner at
// `low`.
[[nodiscard]] constexpr Box made_envelope(Cell low) {
    return {.low = low, .size = {4 * kColumnCells, 8 * kFloorCells, 4 * kColumnCells}};
}

// The most floors an envelope may hold.
constexpr std::int32_t kMostEnvelopeFloors = 31;

// The dungeon of a seed in an envelope. The envelope has to hold two
// columns from west to east, one from north to south and five floors, at
// the least, and no more floors than `kMostEnvelopeFloors`: anything else
// is refused.
[[nodiscard]] MadeDungeon made_dungeon(std::uint64_t seed, const Box& envelope);

// Where the way into the dungeon of an envelope comes through its west
// face: the middle of its sill. It is the same for every seed.
[[nodiscard]] Position made_mouth(const Box& envelope);

// Each room piece by itself in a block of rock, with a circuit that begins
// at its hub and follows every path of the piece out and back: to each
// doorway, to each place a key can lie, and to the gold. For checking that
// the pieces can be got about in as they say.
[[nodiscard]] std::vector<Dungeon> room_piece_trials(Cell low);

} // namespace world
