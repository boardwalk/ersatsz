#pragma once

#include "world/pieces.h"
#include "world/position.h"
#include "world/spaces.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// The first place to explore, placed by hand: a field with a dungeon under it.
//
// On the surface a trench with a ramp leads down into the start room, and a
// shaft with a kerb round it drops straight into the pit room: a quick way in
// and no way out. Below, a corridor with a hurdle leads from the start room to
// the pit room, which is crossed on stepping stones or through the pit by its
// ramps. Three ways go on down from there to the lower room, where three
// pillars lead up to the gold: a passage of big steps, a passage with a long
// ramp, and a low tunnel from the floor of the pit that runs under the pit
// room's far bank.
//
// It is all solid rock except for those hollows, so everything below has
// walls and a roof.
namespace world {

class MapLand;

// The land that a level is part of, if it is: see world/land.h.
struct Land {
    // For the made-up land, where it is centred. For the land of a map,
    // only where the level starts: a map says where its own land is.
    Cell centre;
    // The land of a map, if that is what the land is, or nothing for the
    // made-up land. Whoever makes the land keeps it for as long as the land
    // is used.
    const MapLand* map = nullptr;
    // The level's own ground reaches this many cells each way from the
    // centre, in blocks this many cells on a side.
    std::int32_t reach = 0;
    std::int32_t block = 0;
    // How many sizes of block the land is drawn in.
    std::int32_t levels = 0;
    // How many of the level's pieces, the first of them, are its blocks of
    // ground, and how far down those go, in cells.
    std::size_t ground_pieces = 0;
    std::int32_t bottom = 0;
    // Where the surface of a map's land is taken away, for a way into the
    // ground to be cut there: seen from above, a square of the ground that
    // is wholly inside one of these boxes has no surface, in blocks of any
    // size, neither drawn nor stood on, and nothing there is in the ground.
    // Only how far they reach east and south counts. A hole that is to show
    // exactly is on the corners of the blocks it is to show in.
    std::vector<Box> holes;
};

// A way from one place to another at once: a doorway standing upright in
// the air, which whatever goes through it, from either side, comes out of
// somewhere else. It goes one way: there is no doorway where it leads, unless
// another portal is put there. Where it leads need not have been seen first.
//
// What goes through comes out as far from where it leads as it was from the
// doorway, and turned as the portal turns: something a metre east of the
// middle of the doorway's foot comes out a metre east of `to`, if the portal
// does not turn, or a metre south if it turns a quarter.
struct Portal {
    // The middle of the doorway's foot.
    Position at;
    // Which way the doorway faces, in quarter turns from east towards south;
    // a doorway facing east is gone through going east or west.
    std::uint8_t facing = 0;
    // Where the middle of the doorway's foot leads.
    Position to;
    // How far what goes through is turned, in quarter turns from east towards
    // south.
    std::uint8_t turn = 0;
};

// How big a portal's doorway is, in metres.
constexpr float kPortalWide = 2.0F;
constexpr float kPortalHigh = 3.0F;

// A direction turned by so many quarter turns about the upright, from east
// towards south. Exact.
[[nodiscard]] constexpr Vec3 quarter_turned(Vec3 v, std::uint8_t quarters) {
    switch (quarters % 4U) {
    case 1:
        return {-v.z, v.y, v.x};
    case 2:
        return {-v.x, v.y, -v.z};
    case 3:
        return {v.z, v.y, -v.x};
    default:
        return v;
    }
}

// Where something at `place` comes out of a portal, if it goes through.
[[nodiscard]] Position through(const Portal& portal, const Position& place);

// Where something that came out of a portal at `place` went in: through,
// the other way.
[[nodiscard]] Position back_through(const Portal& portal, const Position& place);

// Whether something whose middle goes from `from` to `to` goes through a
// portal's doorway on the way.
[[nodiscard]] bool goes_through(const Portal& portal, const Position& from, const Position& to);

// The cells a portal's doorway can be gone through in, whichever way it
// faces: what has to be near for it to be.
[[nodiscard]] Box portal_reach(const Portal& portal);

// A door that is locked, and its key. The door is solid until whoever holds
// the key comes up to it, and then it is gone for good. The key lies where
// it is until someone comes to it, who then holds it for good.
struct Lock {
    // What the door fills while it is shut.
    Box door;
    // Where the key lies: on the floor there.
    Position key;
    // Which lock it is: no other lock in the world has the same. A dungeon
    // made on its own numbers its locks from nought; whatever places it in
    // a world with others numbers them again.
    std::uint64_t id = 0;
};

struct Dungeon {
    std::vector<Piece> pieces;
    // The places there are to be in, beside the open air: every hollow in
    // the ground. First the rooms and passages, which have a roof over them;
    // then the hollows that are open to the sky, which are the trench and
    // the shaft.
    std::vector<Space> spaces;
    // How many of the spaces, the last of them, are open to the sky.
    std::size_t open_spaces = 0;
    // The open air: all the air over the field, and the hollows that are
    // open to it. It is one more place to be in, with the sky for a roof,
    // and the open hollows are places inside it.
    Space sky;
    // The land round about, for a level that is a part of one. Its blocks of
    // ground are among the pieces, to be stood on; what is drawn of the
    // ground is the land's surface.
    std::optional<Land> land;
    // The ways out of it, or on from it, that there are.
    std::vector<Portal> portals;
    // Its locked doors, each with its key.
    std::vector<Lock> locks;
    // Where a player's feet start.
    Position start;
    // Places to stand, in order, that lead from the start to the gold and back
    // to the start by another way. Tests walk it to prove that the way is
    // open.
    std::vector<Position> circuit;
    // How many of the circuit's places it takes to reach the gold.
    std::size_t places_to_gold = 0;
};

// Whether one of a dungeon's spaces is open to the sky, and so a place inside
// the open air.
[[nodiscard]] constexpr bool open_to_sky(const Dungeon& dungeon, std::size_t space) {
    return space + dungeon.open_spaces >= dungeon.spaces.size();
}

// Where the dungeon is in the world: `base` is level with sea level in the
// dungeon's own terms, near the north-west corner of its start room. This
// base puts the pit across the line between two sectors and the way down
// across sea level, a few sectors from home, so that walking through it
// crosses sectors east and down.
constexpr Cell kFirstDungeonBase(1992, 0, -824);

[[nodiscard]] Dungeon first_dungeon(Cell base);

} // namespace world
