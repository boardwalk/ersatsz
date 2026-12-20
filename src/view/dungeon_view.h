#pragma once

#include "render/renderer.h"
#include "render/scene.h"
#include "work/work.h"
#include "world/dungeon.h"
#include "world/land.h"
#include "world/position.h"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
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
namespace view {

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

// The tiles of a land's surface that several views of the land draw, each
// round its own camera: a tile that more than one of them draws is one
// mesh, for as long as any of them draws it. By its size of block and its
// north-west corner. And the meshes that tiles no longer drawn have given
// up, for the next tiles to take.
struct LandPool {
    struct Tile {
        render::MeshId mesh;
        std::size_t views = 0;
    };
    std::map<std::pair<std::size_t, world::Cell>, Tile> tiles;
    std::vector<render::MeshId> spare;
};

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
        render::PackedMesh mesh;
    };
    // They are made aside, in parts. What has been cut out of the land
    // since they were begun is not cut out of them: how many holes the
    // land had then says which they are.
    struct Making {
        world::Cell round;
        std::size_t holes = 0;
        std::vector<work::Aside<std::vector<Made>>> parts;
    };
    std::optional<Making> making;

    // The tiles it shares with other views of the same land, if it is one
    // of several: every tile it draws is then one of the pool's.
    std::shared_ptr<LandPool> pool;
};

DungeonMeshes add_meshes(render::Renderer& renderer, const world::Dungeon& dungeon);

// A dungeon's meshes without any of its land's surface: for views of it to
// share, each with its own surface.
DungeonMeshes add_piece_meshes(render::Renderer& renderer, const world::Dungeon& dungeon);

// The meshes of one of several views of a dungeon: the pieces that `pieces`
// has, which are the same meshes for all of them, and its land's surface
// drawn round `round`, of tiles from `pool`, which the views share.
DungeonMeshes share_meshes(render::Renderer& renderer, const world::Dungeon& dungeon,
                           const DungeonMeshes& pieces, std::shared_ptr<LandPool> pool,
                           world::Cell round);

// Has a view that shares its land's tiles give them all up: it is done
// with.
void release_land(DungeonMeshes& meshes);

// The meshes of a site that has been placed in a level: of its pieces, and,
// in a level that is part of a land, of the ground round its spaces; and
// the cell both are measured from. Making them takes a while and reads
// nothing but what it is given, so it can be done aside: `land` is the
// level's land, if it has one, as it is with the site's cutting taken out
// of it.
struct SiteMade {
    world::Cell origin;
    render::PackedMesh pieces;
    std::optional<render::PackedMesh> buried;
};
[[nodiscard]] SiteMade make_site(const world::Land* land, const world::Dungeon& site);

// Adds a site's meshes, once made, to the meshes whose pieces the views of
// a level copy; and, once the land's surface has been taken away over its
// cutting, has the tiles that are drawn there made again, at once, each
// once however many of the views draw it. Tiles that are being made aside
// meanwhile are put right when they come (follow_land).
void add_site_pieces(render::Renderer& renderer, DungeonMeshes& meshes, SiteMade made);
void remake_land(render::Renderer& renderer, const world::Dungeon& level,
                 std::span<DungeonMeshes* const> views, const world::Box& over);

// Has the surface of a level's land follow the camera: brings it round
// `focus`, the cell the camera looks at. Only the tiles that this brings in
// are made; the rest are kept as they are. The making is done aside while
// the game goes on, and the tiles change together when it is done and the
// frame has room for it (work/work.h). With `at_once`, it waits for the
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

} // namespace view
