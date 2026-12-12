#include "client/dungeon_view.h"

#include "client/land_mesh.h"
#include "client/piece_mesh.h"
#include "world/land.h"
#include "world/spaces.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace client {

namespace {

render::Vec3 to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

} // namespace

DungeonMeshes add_meshes(render::Renderer& renderer, const world::Dungeon& dungeon) {
    const world::Cell origin =
        dungeon.pieces.empty() ? world::Cell(0, 0, 0) : world::chunk_of(dungeon.pieces.front().low);
    if (!dungeon.land) {
        return {
            .pieces = renderer.add_mesh(pieces_mesh(dungeon.pieces, origin)),
            .origin = origin,
            .buried = {},
            .ground = {},
        };
    }
    // The blocks of ground are stood on and counted, and what is drawn of
    // the ground is the land's surface, in blocks that double in size with
    // each level out.
    const world::Land& land = *dungeon.land;
    const auto split = dungeon.pieces.begin() + static_cast<std::ptrdiff_t>(land.ground_pieces);
    DungeonMeshes meshes{
        .pieces = renderer.add_mesh(pieces_mesh({split, dungeon.pieces.end()}, origin)),
        .origin = origin,
        .buried = renderer.add_mesh(pieces_mesh({dungeon.pieces.begin(), split}, origin)),
        .ground = {},
    };
    LandPatch inner;
    for (std::int32_t level = 0; level < land.levels; ++level) {
        const world::LandLevel drawn = world::land_level(land, level);
        LandPatch patch{
            .land = land.centre,
            .x = drawn.x,
            .z = drawn.z,
            .blocks = drawn.blocks,
            .block = drawn.block,
            .stitched = level + 1 < land.levels,
            .bottom = {},
        };
        if (level > 0) {
            patch.hole_x = inner.x;
            patch.hole_z = inner.z;
            patch.hole_across = inner.blocks * inner.block;
        }
        if (land.levels == 1) {
            patch.bottom = dungeon.pieces.front().low.y;
        }
        const std::int32_t reach = (drawn.blocks * drawn.block) / 2;
        const world::Cell from(patch.x + reach, land.centre.y, patch.z + reach);
        meshes.ground.push_back(
            {.mesh = renderer.add_mesh(land_surface(patch, from)), .origin = from});
        inner = patch;
    }
    return meshes;
}

render::View view_into(const world::Dungeon& dungeon, const DungeonMeshes& meshes, Place place,
                       const world::Position& eye, const world::Position& measured_from,
                       const std::vector<render::Instance>& others,
                       const std::vector<render::Instance>& whole) {
    const auto seen = [&measured_from](const world::Position& position) {
        return to_render(world::from_to(measured_from, position));
    };
    const auto placed = [&seen](render::MeshId mesh, world::Cell origin) {
        return render::Instance{
            .mesh = mesh,
            .transform =
                render::transform(seen(world::position_of(origin)), {}, {1.0F, 1.0F, 1.0F}),
            .color = {},
        };
    };
    render::View view;
    view.solids.push_back(placed(meshes.pieces, meshes.origin));
    for (const DungeonMeshes::Ground& ground : meshes.ground) {
        view.ground.push_back(placed(ground.mesh, ground.origin));
    }
    view.others = others;
    view.whole = whole;
    // A camera inside the place it looks into needs nothing taken away.
    const world::Space& into = place ? dungeon.spaces[*place] : dungeon.sky;
    if (world::inside(into, eye)) {
        // Unless it is in the ground.
        if (dungeon.land && world::in_ground(*dungeon.land, eye)) {
            view.inside = kDark;
        }
        return view;
    }
    if (meshes.buried) {
        view.buried.push_back(placed(*meshes.buried, meshes.origin));
    }
    render::Cut cut{.into = {}, .face = kDark};
    for (const world::Box& box : into.boxes) {
        const render::Vec3 low = seen(world::position_of(box.low));
        cut.into.push_back({.low = low, .high = low + to_render(world::to_metres(box.size))});
    }
    view.cut = std::move(cut);
    return view;
}

} // namespace client
