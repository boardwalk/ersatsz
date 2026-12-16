#pragma once

#include "render/renderer.h"
#include "render/scene.h"
#include "world/dungeon.h"
#include "world/land.h"
#include "world/position.h"

#include <cstddef>
#include <future>
#include <optional>
#include <vector>

// How a dungeon is shown.
//
// The camera looks into one place: one of the dungeon's spaces, or the open
// air. The picture is this:
//
//     Along every line of sight, whatever comes before the line first enters
//     that place is left out. From there on, the world is drawn as any
//     renderer would draw it. Where the line enters the place inside
//     something solid, the solid thing is shown cut through, in the dark.
//
// So a camera can stand in solid rock, or on the far side of three other
// rooms, and see the place it looks into as if nothing were in the way. What
// is in that place hides what is behind it; its walls hide the rooms beyond
// them; and through its doorways the rooms beyond show as far as there is a
// clear line, and no further. A camera inside the place has entered it
// already, so nothing is left out, and it sees what anyone standing there
// would.
//
// The open air is a place like any other, and places can be inside it: a
// trench or a shaft is open to the sky, and is a place of its own all the
// same. The place looked into is the smallest one that the point the camera
// looks at is in. A camera that is in a place which that one is inside has
// nothing left out either: from up in the open air, a trench is seen in the
// field it is dug in. From under the ground it is seen alone, through its
// side, as a room is.
//
// The cut is made against the place, which is a few boxes that the dungeon
// says outright, and not against anything the world is made of. So nothing
// is asked of the world's meshes that an ordinary renderer would not ask:
// they can be any shape, touch, overlap and bury one another's faces. The one
// thing a solid mesh has to be is closed, and only so that a cut can tell
// when it is going through one. Nothing here knows how big a cell is.
namespace client {

// The tiles that a land's surface is drawn in when it is drawn round
// `round`, a list for each size of block, by their north-west corners: every
// tile of the size's square that is not in the square of the size below. A
// land drawn at one size of block is one tile, the whole of it. And the mesh
// of one of them, measured from its own corner.
[[nodiscard]] std::vector<std::vector<world::Cell>> land_tiles(const world::Land& land,
                                                               world::Cell round);
[[nodiscard]] render::MeshData land_tile(const world::Land& land, std::size_t level,
                                         world::Cell corner);

// Where the camera can look: into one of the dungeon's spaces, or into none
// of them, which is the open air.
using Place = std::optional<std::size_t>;

// A dungeon's meshes, as the renderer named them.
struct DungeonMeshes {
    // A mesh, and the cell it is measured from.
    struct Placed {
        render::MeshId mesh;
        world::Cell origin;
        // How much of it is drawn: see render::Instance.
        float shown = 1.0F;
    };
    // Every piece that is drawn as itself: the level's, and those of each
    // site that has been placed in it since.
    std::vector<Placed> pieces;

    // For a level that is part of a land: the blocks of its ground that a
    // cut can go through, as closed shapes, round the level's spaces and
    // those of each site likewise; and the surface of the land, for each
    // size of block: the tiles of it that are drawn, each a mesh measured
    // from its own north-west corner, and the meshes that tiles no longer
    // drawn have given up, for the next tiles to take.
    std::vector<Placed> buried;
    struct Tile {
        world::Cell corner;
        render::MeshId mesh;
    };
    struct Ground {
        world::LandLevel drawn;
        std::vector<Tile> tiles;
        std::vector<render::MeshId> spare;
    };
    std::vector<Ground> ground;
    // The cell that the surface is drawn round.
    world::Cell round;

    // The surface being made to be drawn round another cell, while the
    // camera moves on: the tiles that it will take and are not drawn yet.
    struct Made {
        std::size_t level = 0;
        world::Cell corner;
        render::MeshData mesh;
    };
    struct Making {
        world::Cell round;
        std::future<std::vector<Made>> tiles;
    };
    std::optional<Making> making;
};

DungeonMeshes add_meshes(render::Renderer& renderer, const world::Dungeon& dungeon);

// Adds the meshes of a site that has been placed in a level that is part of
// a land: its pieces, and the ground round its spaces. Once the land's
// surface has been taken away over its cutting, has the tiles that are
// drawn there made again, at once.
void add_site_meshes(render::Renderer& renderer, const world::Dungeon& level, DungeonMeshes& meshes,
                     const world::Dungeon& site, const world::Box& hole);

// Has the surface of a level's land follow the camera: brings it round
// `focus`, the cell the camera looks at. Only the tiles that this brings in
// are made; the rest are kept as they are. The making is done aside while
// the game goes on, and the tiles change together when it is done. With `at_once`, it waits for the
// making instead, so that the same frame always shows the same thing.
void follow_land(render::Renderer& renderer, const world::Dungeon& dungeon, DungeonMeshes& meshes,
                 world::Cell focus, bool at_once);

// The picture of a dungeon for a camera at `eye` that looks at `looked_at`
// and into `place`. The scene is measured from `measured_from`. `others` is
// whatever else is in the world: it is cut like the world. `whole` is what
// must not be cut, which is whatever the camera is there to follow.
//
// Land that is drawn in blocks of several sizes changes from each size to
// the next with distance from what the camera looks at, a little at a time,
// so that nothing jumps where one size gives way to another or when the land
// is brought round somewhere new: see render::FarForm.
[[nodiscard]] render::View view_into(const world::Dungeon& dungeon, const DungeonMeshes& meshes,
                                     Place place, const world::Position& eye,
                                     const world::Position& looked_at,
                                     const world::Position& measured_from,
                                     const std::vector<render::Instance>& others,
                                     const std::vector<render::Instance>& whole);

// The picture of a dungeon beyond a plane, as if every line of sight began
// there, from whatever camera: what is seen through a doorway. As view_into,
// with everything cut like the world.
[[nodiscard]] render::View view_beyond(const DungeonMeshes& meshes, const render::Cut::Plane& plane,
                                       const world::Position& looked_at,
                                       const world::Position& measured_from,
                                       const std::vector<render::Instance>& others);

} // namespace client
