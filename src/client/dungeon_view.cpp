#include "client/dungeon_view.h"

#include "client/land_mesh.h"
#include "client/piece_mesh.h"
#include "world/land.h"
#include "world/spaces.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <optional>
#include <utility>
#include <vector>

namespace client {

namespace {

render::Vec3 to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

} // namespace

namespace {

// The meshes of a land's surface drawn round `round`, for every size of
// block whose square is not what `drawn` has for it, or whose hole is not.
// With nothing drawn yet, that is all of them.
std::vector<DungeonMeshes::Made> make_rings(const world::Land& land, world::Cell round,
                                            const std::vector<world::LandLevel>& drawn,
                                            std::optional<std::int32_t> bottom) {
    std::vector<DungeonMeshes::Made> made;
    world::LandLevel inner;
    bool inner_moved = false;
    for (std::int32_t level = 0; level < land.levels; ++level) {
        const auto index = static_cast<std::size_t>(level);
        const world::LandLevel wanted = world::land_level(land, level, round);
        const bool moved = index >= drawn.size() || !(drawn[index] == wanted);
        if (moved || inner_moved) {
            LandPatch patch{
                .land = land.centre,
                .x = wanted.x,
                .z = wanted.z,
                .blocks = wanted.blocks,
                .block = wanted.block,
                .stitched = level + 1 < land.levels,
                .bottom = bottom,
            };
            if (level > 0) {
                patch.hole_x = inner.x;
                patch.hole_z = inner.z;
                patch.hole_across = inner.blocks * inner.block;
            }
            const std::int32_t reach = (wanted.blocks * wanted.block) / 2;
            const world::Cell from(wanted.x + reach, land.centre.y, wanted.z + reach);
            made.push_back({
                .level = index,
                .drawn = wanted,
                .origin = from,
                .mesh = land_surface(patch, from),
            });
        }
        inner = wanted;
        inner_moved = moved;
    }
    return made;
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
            .round = {},
            .making = {},
        };
    }
    // The blocks of ground are stood on and counted, and what is drawn of
    // the ground is the land's surface, in blocks that double in size with
    // each level out.
    const world::Land& land = *dungeon.land;
    const auto split = dungeon.pieces.begin() + static_cast<std::ptrdiff_t>(land.ground_pieces);
    // The ground that a cut can go through: all of it, for a stretch of land
    // on its own, and otherwise what is round each of the level's spaces.
    std::vector<world::Piece> buried(dungeon.pieces.begin(), split);
    if (land.levels > 1) {
        const auto snapped = [&land](std::int32_t cell) {
            return world::floor_divide(cell, 2 * land.block) * 2 * land.block;
        };
        for (const world::Space& space : dungeon.spaces) {
            for (const world::Box& box : space.boxes) {
                const std::int32_t x = snapped(box.low.x) - (2 * land.block);
                const std::int32_t z = snapped(box.low.z) - (2 * land.block);
                const std::vector<world::Piece> round = world::land_ground(
                    land, x, z, snapped(box.low.x + box.size.x) + (4 * land.block) - x,
                    snapped(box.low.z + box.size.z) + (4 * land.block) - z);
                buried.insert(buried.end(), round.begin(), round.end());
            }
        }
    }
    DungeonMeshes meshes{
        .pieces = renderer.add_mesh(pieces_mesh({split, dungeon.pieces.end()}, origin)),
        .origin = origin,
        .buried = renderer.add_mesh(pieces_mesh(buried, origin)),
        .ground = {},
        .round = land.centre,
        .making = {},
    };
    const std::optional<std::int32_t> bottom =
        land.levels == 1 ? std::optional(land.bottom) : std::nullopt;
    for (const DungeonMeshes::Made& made : make_rings(land, land.centre, {}, bottom)) {
        meshes.ground.push_back({
            .mesh = renderer.add_mesh(made.mesh),
            .origin = made.origin,
            .drawn = made.drawn,
        });
    }
    return meshes;
}

namespace {

// Puts a surface that was being made in place, waiting for the making to be
// done if it is not.
void put_in_place(render::Renderer& renderer, DungeonMeshes& meshes, DungeonMeshes::Making making) {
    for (const DungeonMeshes::Made& made : making.rings.get()) {
        DungeonMeshes::Ground& ground = meshes.ground.at(made.level);
        renderer.replace_mesh(ground.mesh, made.mesh);
        ground.origin = made.origin;
        ground.drawn = made.drawn;
    }
    meshes.round = making.round;
}

} // namespace

void follow_land(render::Renderer& renderer, const world::Dungeon& dungeon, DungeonMeshes& meshes,
                 world::Cell focus, bool at_once) {
    if (!dungeon.land || dungeon.land->levels < 2) {
        return;
    }
    const world::Land land = *dungeon.land;
    // What was being made is put in place once it is all made.
    if (meshes.making && (at_once || meshes.making->rings.wait_for(std::chrono::seconds(0)) ==
                                         std::future_status::ready)) {
        put_in_place(renderer, meshes, std::move(*meshes.making));
        meshes.making.reset();
    }
    // If the finest blocks would sit somewhere else round where the camera
    // looks now, the making starts again from there.
    if (meshes.making ||
        world::land_level(land, 0, focus) == world::land_level(land, 0, meshes.round)) {
        return;
    }
    std::vector<world::LandLevel> drawn;
    drawn.reserve(meshes.ground.size());
    for (const DungeonMeshes::Ground& ground : meshes.ground) {
        drawn.push_back(ground.drawn);
    }
    DungeonMeshes::Making making{
        .round = focus,
        .rings = std::async(std::launch::async,
                            [land, focus, drawn] { return make_rings(land, focus, drawn, {}); }),
    };
    if (at_once) {
        put_in_place(renderer, meshes, std::move(making));
    } else {
        meshes.making = std::move(making);
    }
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
    // A camera inside the place it looks into needs nothing taken away, and
    // nor does one in the open air that looks into a place inside it.
    const world::Space& into = place ? dungeon.spaces[*place] : dungeon.sky;
    const bool within = place && world::open_to_sky(dungeon, *place);
    if (world::inside(into, eye) || (within && world::inside(dungeon.sky, eye))) {
        // Unless it is in the ground.
        if (dungeon.land && world::in_ground(*dungeon.land, meshes.round, eye)) {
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
