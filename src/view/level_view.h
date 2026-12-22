#pragma once

#include "land/land.h"
#include "render/renderer.h"
#include "render/scene.h"
#include "work/work.h"
#include "world/level.h"
#include "world/position.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// How a level is shown: its pieces, and the surface of its land drawn round
// what the camera looks at, as the renderer's instances; and the views of
// them.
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

// Where something is: in one of the level's spaces, or in none of them,
// which is the open air.
using Place = std::optional<std::size_t>;

// The tiles of a land's surface that several views of the land draw, each
// round its own camera: a tile that more than one of them draws is one
// mesh, for as long as any of them draws it. By its size of block and its
// north-west corner. And the meshes that tiles no longer drawn have given
// up, for the next tiles to take.
struct LandPool {
    // A tile, the instance that draws it, how many views draw it and with
    // which of their bits.
    struct Tile {
        render::MeshId mesh;
        render::InstanceId instance;
        std::size_t views = 0;
        std::uint32_t seen_by = 0;
    };
    std::map<std::pair<std::size_t, world::Cell>, Tile> tiles;
    std::vector<render::MeshId> spare;
};

// A level's meshes, as the renderer named them.
struct LevelMeshes {
    // The meshes of some pieces, one for each, and the cell they are all
    // measured from.
    struct Placed {
        std::vector<render::MeshId> meshes;
        // And what the map shows of their roofed places, one for each, in
        // the order of the level's spaces (view/place_mesh.h).
        std::vector<render::MeshId> places;
        world::Cell origin;
        // How much of it is drawn: see render::Instance.
        float shown = 1.0F;
    };
    // Every piece that is drawn as itself: the level's, and those of each
    // site that has been placed in it since.
    std::vector<Placed> pieces;

    // For a level that is part of a land: the surface of the land, for each
    // size of block: the tiles of it that are drawn, each a mesh measured
    // from its own north-west corner, and the meshes that tiles no longer
    // drawn have given up, for the next tiles to take.
    struct Tile {
        world::Cell corner;
        render::MeshId mesh;
        render::InstanceId instance;
    };
    struct Ground {
        land::LandLevel drawn;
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
    // since they were begun is not cut out of them, and what has been
    // filled in again is not filled in: the holes the land had then say
    // which those are.
    struct Making {
        world::Cell round;
        std::vector<world::Box> holes;
        std::vector<work::Aside<std::vector<Made>>> parts;
    };
    std::optional<Making> making;

    // The tiles it shares with other views of the same land, if it is one
    // of several: every tile it draws is then one of the pool's.
    std::shared_ptr<LandPool> pool;
    // The views its tiles are drawn in, as render::Instance::views has them.
    std::uint32_t views = 0;
};

// Where what is at `position` is measured from when it is drawn: the lowest
// corner of its sector, in whole metres as render::Instance::at has it, and
// as a position to measure from.
struct Anchor {
    std::array<std::int64_t, 3> at{};
    world::Position from;
};
[[nodiscard]] Anchor anchor_of(const world::Position& position);

// Instances given whole every frame, which the renderer keeps, in a group
// and views of their own: each frame as many are kept as are given, each
// changed to be what it is given, by its place among them. Taken out when
// they are no longer kept.
class Kept {
public:
    Kept(render::Renderer& renderer, render::Group group, std::uint32_t views)
        : renderer_(&renderer), group_(group), views_(views) {}
    ~Kept();
    Kept(const Kept&) = delete;
    Kept& operator=(const Kept&) = delete;
    Kept(Kept&& other) noexcept;
    Kept& operator=(Kept&& other) noexcept;

    void keep(std::vector<render::Instance> instances);

private:
    void clear() noexcept;

    render::Renderer* renderer_;
    render::Group group_;
    std::uint32_t views_;
    std::vector<render::InstanceId> ids_;
};

// The level's pieces, as instances: one for each piece; and what the map
// shows of its roofed places, one for each.
[[nodiscard]] std::vector<render::Instance> piece_instances(const LevelMeshes& meshes);
[[nodiscard]] std::vector<render::Instance> place_instances(const LevelMeshes& meshes);

// The tiles of the land's surface are drawn in `views`: see
// render::Instance::views.
LevelMeshes add_meshes(render::Renderer& renderer, const world::Level& level, std::uint32_t views);

// A level's meshes without any of its land's surface: for views of it to
// share, each with its own surface.
LevelMeshes add_piece_meshes(render::Renderer& renderer, const world::Level& level);

// The meshes of one of several views of a level: the pieces that `pieces`
// has, which are the same meshes for all of them, and its land's surface
// drawn round `round`, in `views`, of tiles from `pool`, which the views
// share.
LevelMeshes share_meshes(render::Renderer& renderer, const world::Level& level,
                         const LevelMeshes& pieces, std::shared_ptr<LandPool> pool,
                         world::Cell round, std::uint32_t views);

// Has a view that shares its land's tiles give them all up: it is done
// with.
void release_land(render::Renderer& renderer, LevelMeshes& meshes);

// The meshes of a site's pieces and of what the map shows of its places,
// and the cell they are measured from. Making them takes a while and reads
// nothing but what it is given, so it can be done aside.
struct SiteMade {
    world::Cell origin;
    std::vector<render::PackedMesh> pieces;
    std::vector<render::PackedMesh> places;
};
[[nodiscard]] SiteMade make_site(const world::Level& site);

// Once the land's surface has been taken away over a site's cutting, or
// is whole again where one was, has the tiles that are drawn there made
// again, at once, each once however many of the views draw it. Tiles that
// are being made aside meanwhile are put right when they come
// (follow_land).
void remake_land(render::Renderer& renderer, const world::Level& level,
                 std::span<LevelMeshes* const> views, const world::Box& over);

// Has the surface of a level's land follow the camera: brings it round
// `focus`, the cell the camera looks at. Only the tiles that this brings in
// are made; the rest are kept as they are. The making is done aside while
// the game goes on, and the tiles change together when it is done and the
// frame has room for it (work/work.h). With `at_once`, it waits for the
// making instead, so that the same frame always shows the same thing.
void follow_land(render::Renderer& renderer, const world::Level& level, LevelMeshes& meshes,
                 world::Cell focus, bool at_once);

// The picture of a level for a camera that looks at `looked_at`, of the
// instances that have the bit `seen`; and only of what is beyond `beyond`,
// if there is a plane, which is what is seen through a doorway. The scene
// is measured from `measured_from`.
//
// Land that is drawn in blocks of several sizes changes from each size to
// the next with distance from what the camera looks at, a little at a time,
// so that nothing jumps where one size gives way to another or when the land
// is brought round somewhere new: see render::FarForm.
[[nodiscard]] render::View view_of(const LevelMeshes& meshes, const world::Position& looked_at,
                                   const world::Position& measured_from, std::uint32_t seen,
                                   std::optional<render::View::Plane> beyond = std::nullopt);

} // namespace view
