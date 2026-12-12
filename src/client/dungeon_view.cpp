#include "client/dungeon_view.h"

#include "client/piece_mesh.h"
#include "world/spaces.h"

namespace client {

namespace {

render::Vec3 to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

} // namespace

DungeonMeshes add_meshes(render::Renderer& renderer, const world::Dungeon& dungeon) {
    const world::Cell origin =
        dungeon.pieces.empty() ? world::Cell(0, 0, 0) : world::chunk_of(dungeon.pieces.front().low);
    return {
        .pieces = renderer.add_mesh(pieces_mesh(dungeon.pieces, origin)),
        .origin = origin,
    };
}

render::View view_into(const world::Dungeon& dungeon, const DungeonMeshes& meshes, Place place,
                       const world::Position& eye, const world::Position& measured_from,
                       const std::vector<render::Instance>& others,
                       const std::vector<render::Instance>& whole) {
    const auto seen = [&measured_from](const world::Position& position) {
        return to_render(world::from_to(measured_from, position));
    };
    render::View view;
    view.solids.push_back({
        .mesh = meshes.pieces,
        .transform =
            render::transform(seen(world::position_of(meshes.origin)), {}, {1.0F, 1.0F, 1.0F}),
        .color = {},
    });
    view.others = others;
    view.whole = whole;
    // A camera inside the place it looks into needs nothing taken away.
    const world::Space& into = place ? dungeon.spaces[*place] : dungeon.sky;
    if (world::inside(into, eye)) {
        return view;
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
