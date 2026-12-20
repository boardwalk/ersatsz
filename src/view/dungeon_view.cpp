#include "view/dungeon_view.h"

#include "view/land_mesh.h"
#include "view/piece_mesh.h"
#include "work/work.h"
#include "world/land.h"
#include "world/spaces.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace view {

namespace {

// A view is cut into the boxes of a space, and the renderer takes only so
// many: whatever makes spaces keeps to as many.
static_assert(world::kMostSpaceBoxes <= render::kMaxCutBoxes);

render::Vec3 to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

// Ground in blocks of one size begins to turn into the next size this much
// of the way out to where it ends: a little further out than the size below
// ever reaches.
constexpr float kFarFrom = 0.625F;

// One tile of a land's surface: which size of block, and its north-west
// corner.
struct Wanted {
    std::size_t level = 0;
    world::Cell corner;
};

} // namespace

std::vector<std::vector<world::Cell>> land_tiles(const world::Land& land, world::Cell round) {
    std::vector<std::vector<world::Cell>> tiles(static_cast<std::size_t>(land.levels));
    world::LandLevel inner;
    for (std::int32_t level = 0; level < land.levels; ++level) {
        const world::LandLevel drawn = world::land_level(land, level, round);
        std::vector<world::Cell>& of_level = tiles[static_cast<std::size_t>(level)];
        if (land.levels == 1) {
            of_level.emplace_back(drawn.x, land.centre.y, drawn.z);
            break;
        }
        const std::int32_t tile = world::kLandTile * drawn.block;
        const std::int32_t hole = level > 0 ? inner.blocks * inner.block : 0;
        for (std::int32_t x = drawn.x; x < drawn.x + (drawn.blocks * drawn.block); x += tile) {
            for (std::int32_t z = drawn.z; z < drawn.z + (drawn.blocks * drawn.block); z += tile) {
                const bool in_hole =
                    x >= inner.x && x < inner.x + hole && z >= inner.z && z < inner.z + hole;
                if (!in_hole) {
                    of_level.emplace_back(x, land.centre.y, z);
                }
            }
        }
        inner = drawn;
    }
    return tiles;
}

namespace {

// The mesh of one tile, measured from its own corner.
render::MeshData make_tile(const world::Land& land, const Wanted& wanted) {
    const auto level = static_cast<std::int32_t>(wanted.level);
    const world::LandLevel drawn = world::land_level(land, level, land.centre);
    const bool alone = land.levels == 1;
    const LandPatch patch{
        .land = land,
        .x = wanted.corner.x,
        .z = wanted.corner.z,
        .blocks = alone ? drawn.blocks : world::kLandTile,
        .block = drawn.block,
        .far_form = level + 1 < land.levels,
        .joined = !alone,
        // Hollows show only in the nearest and finest blocks. Further off
        // they would have to open and close as blocks changed size.
        .hollows = level == 0,
        .bottom = alone ? std::optional(land.bottom) : std::nullopt,
    };
    return land_surface(patch, wanted.corner);
}

} // namespace

render::MeshData land_tile(const world::Land& land, std::size_t level, world::Cell corner) {
    return make_tile(land, {.level = level, .corner = corner});
}

namespace {

// The land's surface is made in tiles a few at a time, as the camera moves,
// and put in place a batch a frame.
const work::Kind kLandWork("view.land");

// The meshes of some tiles, one after another.
std::vector<DungeonMeshes::Made> make_some(const world::Land& land,
                                           std::span<const Wanted> wanted) {
    std::vector<DungeonMeshes::Made> made;
    made.reserve(wanted.size());
    for (const Wanted& tile : wanted) {
        made.push_back({
            .level = tile.level,
            .corner = tile.corner,
            .mesh = render::pack(make_tile(land, tile)),
        });
    }
    return made;
}

// Begins making the meshes of tiles aside, in as many parts as there are
// threads for it and no part of fewer than four, but for `kept` of them,
// which are left for whoever asked to make. Which thread makes which makes
// no difference to what is made.
std::vector<work::Aside<std::vector<DungeonMeshes::Made>>>
start_tiles(const std::shared_ptr<const world::Land>& land,
            const std::shared_ptr<const std::vector<Wanted>>& wanted, std::size_t kept) {
    const std::size_t count = wanted->size() - kept;
    const std::size_t parts =
        std::clamp<std::size_t>(count / 4, count == 0 ? 0 : 1, work::threads());
    std::vector<work::Aside<std::vector<DungeonMeshes::Made>>> making;
    making.reserve(parts);
    for (std::size_t part = 0; part < parts; ++part) {
        const std::size_t first = kept + (count * part / parts);
        const std::size_t end = kept + (count * (part + 1) / parts);
        making.push_back(work::aside([land, wanted, first, end] {
            return make_some(*land, std::span(*wanted).subspan(first, end - first));
        }));
    }
    return making;
}

// The tiles that were being made, all of them, waited for if need be.
std::vector<DungeonMeshes::Made>
gathered(std::vector<work::Aside<std::vector<DungeonMeshes::Made>>>& parts) {
    std::vector<DungeonMeshes::Made> made;
    for (work::Aside<std::vector<DungeonMeshes::Made>>& part : parts) {
        std::vector<DungeonMeshes::Made> some = part.take();
        std::ranges::move(some, std::back_inserter(made));
    }
    return made;
}

// The meshes of tiles, made now: aside, on as many threads as there are
// for it, and a share of them here meanwhile.
std::vector<DungeonMeshes::Made> make_tiles(const world::Land& land,
                                            const std::vector<Wanted>& wanted) {
    // A few are sooner made here than handed out.
    const std::size_t here =
        wanted.size() < 8 ? wanted.size() : wanted.size() / (work::threads() + 1);
    std::vector<work::Aside<std::vector<DungeonMeshes::Made>>> parts =
        start_tiles(std::make_shared<const world::Land>(land),
                    std::make_shared<const std::vector<Wanted>>(wanted), here);
    std::vector<DungeonMeshes::Made> made = make_some(land, std::span(wanted).first(here));
    std::ranges::move(gathered(parts), std::back_inserter(made));
    return made;
}

// The tiles of a land drawn round `round` that are not among `drawn`, nor
// among those that other views have made, in `pool`, if there is one.
std::vector<Wanted> missing(const world::Land& land, world::Cell round,
                            const std::vector<DungeonMeshes::Ground>& drawn,
                            const LandPool* pool = nullptr) {
    const std::vector<std::vector<world::Cell>> tiles = land_tiles(land, round);
    std::vector<Wanted> wanted;
    for (std::size_t level = 0; level < tiles.size(); ++level) {
        std::set<world::Cell> have;
        if (level < drawn.size()) {
            for (const DungeonMeshes::Tile& tile : drawn[level].tiles) {
                have.insert(tile.corner);
            }
        }
        for (const world::Cell corner : tiles[level]) {
            if (!have.contains(corner) &&
                (pool == nullptr || !pool->tiles.contains({level, corner}))) {
                wanted.push_back({.level = level, .corner = corner});
            }
        }
    }
    return wanted;
}

// A view gives up a tile it drew: its mesh is spare, once no other view
// draws it either.
void give_up(DungeonMeshes& meshes, std::size_t level, const DungeonMeshes::Tile& tile) {
    if (!meshes.pool) {
        meshes.ground.at(level).spare.push_back(tile.mesh);
        return;
    }
    const auto shared = meshes.pool->tiles.find({level, tile.corner});
    if (shared != meshes.pool->tiles.end() && --shared->second.views == 0) {
        meshes.pool->spare.push_back(shared->second.mesh);
        meshes.pool->tiles.erase(shared);
    }
}

// A view takes a tile to draw: the mesh another view has made of it, if
// they share their tiles and one has; or else one made of `made`, a mesh
// that is spare if there is one.
void take(render::Renderer& renderer, DungeonMeshes& meshes, std::size_t level, world::Cell corner,
          render::PackedMesh made) {
    DungeonMeshes::Ground& ground = meshes.ground.at(level);
    LandPool* pool = meshes.pool.get();
    if (pool != nullptr) {
        const auto shared = pool->tiles.find({level, corner});
        if (shared != pool->tiles.end()) {
            shared->second.views += 1;
            ground.tiles.push_back({.corner = corner, .mesh = shared->second.mesh});
            return;
        }
    }
    std::vector<render::MeshId>& spare = pool != nullptr ? pool->spare : ground.spare;
    render::MeshId mesh;
    if (spare.empty()) {
        mesh = renderer.add_mesh(std::move(made));
    } else {
        mesh = spare.back();
        spare.pop_back();
        renderer.replace_mesh(mesh, std::move(made));
    }
    if (pool != nullptr) {
        pool->tiles[{level, corner}] = {.mesh = mesh, .views = 1};
    }
    ground.tiles.push_back({.corner = corner, .mesh = mesh});
}

// The first part of having the land be drawn round `round`: the tiles that
// are no longer part of it give up their meshes.
void give_up_others(const world::Land& land, DungeonMeshes& meshes, world::Cell round) {
    const std::vector<std::vector<world::Cell>> tiles = land_tiles(land, round);
    meshes.ground.resize(tiles.size());
    for (std::size_t level = 0; level < tiles.size(); ++level) {
        DungeonMeshes::Ground& ground = meshes.ground[level];
        ground.drawn = world::land_level(land, static_cast<std::int32_t>(level), round);
        const std::set<world::Cell> wanted(tiles[level].begin(), tiles[level].end());
        std::vector<DungeonMeshes::Tile> kept;
        for (const DungeonMeshes::Tile& tile : ground.tiles) {
            if (wanted.contains(tile.corner)) {
                kept.push_back(tile);
            } else {
                give_up(meshes, level, tile);
            }
        }
        meshes.ground[level].tiles = std::move(kept);
    }
}

// The last part, once the tiles that were made have been taken: the tiles
// that were not made because another view had them, when it was asked what
// was missing. Its mesh is taken; or if it has given the tile up since, the
// tile is made now.
void take_shared(render::Renderer& renderer, const world::Land& land, DungeonMeshes& meshes,
                 world::Cell round) {
    const std::vector<std::vector<world::Cell>> tiles = land_tiles(land, round);
    for (std::size_t level = 0; meshes.pool && level < tiles.size(); ++level) {
        std::set<world::Cell> have;
        for (const DungeonMeshes::Tile& tile : meshes.ground[level].tiles) {
            have.insert(tile.corner);
        }
        for (const world::Cell corner : tiles[level]) {
            if (have.contains(corner)) {
                continue;
            }
            const bool shared = meshes.pool->tiles.contains({level, corner});
            take(renderer, meshes, level, corner,
                 shared ? render::PackedMesh{}
                        : render::pack(make_tile(land, Wanted{.level = level, .corner = corner})));
        }
    }
    meshes.round = round;
}

// Has the land be drawn round `round`: the tiles that are no longer part of
// it give up their meshes, and the tiles that were made take them over.
void put_in_place(render::Renderer& renderer, const world::Land& land, DungeonMeshes& meshes,
                  world::Cell round, std::vector<DungeonMeshes::Made> made) {
    give_up_others(land, meshes, round);
    for (DungeonMeshes::Made& tile : made) {
        take(renderer, meshes, tile.level, tile.corner, std::move(tile.mesh));
    }
    take_shared(renderer, land, meshes, round);
}

// Has all of a land's surface drawn round `round`, at once: every tile, a
// few hundred at a time, so that not all of them are held as they were made
// at once.
void bring_land(render::Renderer& renderer, const world::Land& land, DungeonMeshes& meshes,
                world::Cell round) {
    const std::vector<Wanted> all = missing(land, round, meshes.ground, meshes.pool.get());
    constexpr std::size_t kAtATime = 512;
    give_up_others(land, meshes, round);
    for (std::size_t first = 0; first < all.size(); first += kAtATime) {
        const std::size_t end = std::min(all.size(), first + kAtATime);
        for (DungeonMeshes::Made& tile :
             make_tiles(land, {all.begin() + static_cast<std::ptrdiff_t>(first),
                               all.begin() + static_cast<std::ptrdiff_t>(end)})) {
            take(renderer, meshes, tile.level, tile.corner, std::move(tile.mesh));
        }
    }
    // Only once all that was missing is made: before, the tiles still to
    // come would be taken for ones another view had given up.
    take_shared(renderer, land, meshes, round);
}

} // namespace

namespace {

// The cell that pieces are measured from when drawn: the corner of the
// chunk the first of them is in.
world::Cell origin_of(const std::vector<world::Piece>& pieces) {
    return pieces.empty() ? world::Cell(0, 0, 0)
                          : world::chunk_of(world::cell_of(pieces.front().at));
}

// The blocks of a land's ground round each of some spaces, which is what a
// cut into one of them goes through, for a land drawn in blocks of several
// sizes.
std::vector<world::Piece> ground_round(const world::Land& land,
                                       const std::vector<world::Space>& spaces) {
    std::vector<world::Piece> ground;
    if (land.levels < 2) {
        return ground;
    }
    const auto snapped = [&land](std::int32_t cell) {
        return world::floor_divide(cell, 2 * land.block) * 2 * land.block;
    };
    for (const world::Space& space : spaces) {
        for (const world::Box& box : space.boxes) {
            const std::int32_t x = snapped(box.low.x) - (2 * land.block);
            const std::int32_t z = snapped(box.low.z) - (2 * land.block);
            const std::vector<world::Piece> round = world::land_ground(
                land, x, z, snapped(box.low.x + box.size.x) + (4 * land.block) - x,
                snapped(box.low.z + box.size.z) + (4 * land.block) - z);
            ground.insert(ground.end(), round.begin(), round.end());
        }
    }
    return ground;
}

// Makes again, at once, every tile of a land's surface that is drawn and
// has any of a box under it, seen from above.
void remake_tiles(render::Renderer& renderer, const world::Land& land, DungeonMeshes& meshes,
                  const world::Box& over) {
    for (std::size_t level = 0; level < meshes.ground.size(); ++level) {
        const DungeonMeshes::Ground& ground = meshes.ground[level];
        const std::int32_t across = land.levels == 1 ? ground.drawn.blocks * ground.drawn.block
                                                     : world::kLandTile * ground.drawn.block;
        for (const DungeonMeshes::Tile& tile : ground.tiles) {
            if (tile.corner.x < over.low.x + over.size.x && over.low.x < tile.corner.x + across &&
                tile.corner.z < over.low.z + over.size.z && over.low.z < tile.corner.z + across) {
                const Wanted wanted{.level = level, .corner = tile.corner};
                renderer.replace_mesh(tile.mesh, make_tile(land, wanted));
            }
        }
    }
}

} // namespace

DungeonMeshes add_meshes(render::Renderer& renderer, const world::Dungeon& dungeon) {
    DungeonMeshes meshes = add_piece_meshes(renderer, dungeon);
    if (dungeon.land) {
        bring_land(renderer, *dungeon.land, meshes, dungeon.land->centre);
    }
    return meshes;
}

DungeonMeshes share_meshes(render::Renderer& renderer, const world::Dungeon& dungeon,
                           const DungeonMeshes& pieces, std::shared_ptr<LandPool> pool,
                           world::Cell round) {
    DungeonMeshes meshes{
        .pieces = pieces.pieces,
        .buried = pieces.buried,
        .ground = {},
        .round = round,
        .making = {},
        .pool = std::move(pool),
    };
    if (dungeon.land) {
        bring_land(renderer, *dungeon.land, meshes, round);
    }
    return meshes;
}

void release_land(DungeonMeshes& meshes) {
    // What was being made is not wanted.
    meshes.making.reset();
    for (std::size_t level = 0; level < meshes.ground.size(); ++level) {
        for (const DungeonMeshes::Tile& tile : meshes.ground[level].tiles) {
            give_up(meshes, level, tile);
        }
        meshes.ground[level].tiles.clear();
    }
}

DungeonMeshes add_piece_meshes(render::Renderer& renderer, const world::Dungeon& dungeon) {
    const world::Cell origin = origin_of(dungeon.pieces);
    if (!dungeon.land) {
        const DungeonMeshes::Placed pieces{
            .mesh = renderer.add_mesh(pieces_mesh(dungeon.pieces, origin)),
            .origin = origin,
        };
        return {
            .pieces = {pieces},
            .buried = {},
            .ground = {},
            .round = {},
            .making = {},
            .pool = {},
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
    const std::vector<world::Piece> round = ground_round(land, dungeon.spaces);
    buried.insert(buried.end(), round.begin(), round.end());
    const DungeonMeshes::Placed pieces{
        .mesh = renderer.add_mesh(pieces_mesh({split, dungeon.pieces.end()}, origin)),
        .origin = origin,
    };
    const DungeonMeshes::Placed ground{
        .mesh = renderer.add_mesh(pieces_mesh(buried, origin)),
        .origin = origin,
    };
    return {
        .pieces = {pieces},
        .buried = {ground},
        .ground = {},
        .round = land.centre,
        .making = {},
        .pool = {},
    };
}

SiteMade make_site(const world::Land* land, const world::Dungeon& site) {
    SiteMade made{
        .origin = origin_of(site.pieces),
        .pieces = {},
        .buried = std::nullopt,
    };
    made.pieces = render::pack(pieces_mesh(site.pieces, made.origin));
    if (land != nullptr) {
        made.buried = render::pack(pieces_mesh(ground_round(*land, site.spaces), made.origin));
    }
    return made;
}

void add_site_pieces(render::Renderer& renderer, DungeonMeshes& meshes, SiteMade made) {
    meshes.pieces.push_back({
        .mesh = renderer.add_mesh(std::move(made.pieces)),
        .origin = made.origin,
    });
    if (made.buried) {
        meshes.buried.push_back({
            .mesh = renderer.add_mesh(std::move(*made.buried)),
            .origin = made.origin,
        });
    }
}

void remake_land(render::Renderer& renderer, const world::Dungeon& level,
                 std::span<DungeonMeshes* const> views, const world::Box& over) {
    if (!level.land) {
        return;
    }
    const world::Land& land = *level.land;
    // Each mesh once, however many of the views draw its tile.
    std::set<std::uint32_t> remade;
    for (DungeonMeshes* meshes : views) {
        for (std::size_t level_of = 0; level_of < meshes->ground.size(); ++level_of) {
            const DungeonMeshes::Ground& ground = meshes->ground[level_of];
            const std::int32_t across = land.levels == 1 ? ground.drawn.blocks * ground.drawn.block
                                                         : world::kLandTile * ground.drawn.block;
            for (const DungeonMeshes::Tile& tile : ground.tiles) {
                if (tile.corner.x < over.low.x + over.size.x &&
                    over.low.x < tile.corner.x + across &&
                    tile.corner.z < over.low.z + over.size.z &&
                    over.low.z < tile.corner.z + across && remade.insert(tile.mesh.value).second) {
                    renderer.replace_mesh(
                        tile.mesh,
                        make_tile(land, Wanted{.level = level_of, .corner = tile.corner}));
                }
            }
        }
    }
}

void follow_land(render::Renderer& renderer, const world::Dungeon& dungeon, DungeonMeshes& meshes,
                 world::Cell focus, bool at_once) {
    if (!dungeon.land || dungeon.land->levels < 2) {
        return;
    }
    const world::Land land = *dungeon.land;
    // What was being made is put in place once it is all made and the frame
    // has room for it; and whatever has been cut out of the land since it
    // was begun is then cut out of it.
    if (meshes.making) {
        if (!at_once && (!std::ranges::all_of(meshes.making->parts, [](const auto& part) {
                return part.ready();
            }) || !work::may_begin(kLandWork))) {
            return;
        }
        const work::Item timed(kLandWork);
        put_in_place(renderer, land, meshes, meshes.making->round, gathered(meshes.making->parts));
        for (std::size_t hole = meshes.making->holes; hole < land.holes.size(); ++hole) {
            remake_tiles(renderer, land, meshes, land.holes[hole]);
        }
        meshes.making.reset();
    }
    // If the finest blocks would sit somewhere else round where the camera
    // looks now, the tiles that brings in are made, from there.
    if (world::land_level(land, 0, focus) == world::land_level(land, 0, meshes.round)) {
        return;
    }
    std::vector<Wanted> wanted = missing(land, focus, meshes.ground, meshes.pool.get());
    if (at_once) {
        put_in_place(renderer, land, meshes, focus, make_tiles(land, wanted));
        return;
    }
    meshes.making = DungeonMeshes::Making{
        .round = focus,
        .holes = land.holes.size(),
        .parts = start_tiles(std::make_shared<const world::Land>(land),
                             std::make_shared<const std::vector<Wanted>>(std::move(wanted)), 0),
    };
}

namespace {

// What a view of a dungeon draws, before anything is cut from it: see
// view_into.
render::View everything(const DungeonMeshes& meshes, const world::Position& looked_at,
                        const world::Position& measured_from,
                        const std::vector<render::Instance>& others,
                        const std::vector<render::Instance>& whole) {
    const auto seen = [&measured_from](const world::Position& position) {
        return to_render(world::from_to(measured_from, position));
    };
    const auto placed = [&seen](const DungeonMeshes::Placed& what) {
        return render::Instance{
            .mesh = what.mesh,
            .transform =
                render::transform(seen(world::position_of(what.origin)), {}, {1.0F, 1.0F, 1.0F}),
            .color = {},
            .far_form = {},
            .shown = what.shown,
        };
    };
    render::View view;
    for (const DungeonMeshes::Placed& pieces : meshes.pieces) {
        view.solids.push_back(placed(pieces));
    }
    for (std::size_t level = 0; level < meshes.ground.size(); ++level) {
        const DungeonMeshes::Ground& ground = meshes.ground[level];
        std::optional<render::FarForm> far_form;
        if (level + 1 < meshes.ground.size()) {
            // Each size of block has turned into the next by a step short of
            // where it ends, which is as near as its end ever is to what
            // the camera looks at; and has not begun to where the size
            // below ends, which is never much more than half as far.
            const auto cells = [](std::int32_t count) {
                return static_cast<float>(count) * world::kCellSize;
            };
            const std::int32_t reach = (ground.drawn.blocks * ground.drawn.block) / 2;
            // The size below reaches half as far, and may lie up to one of
            // its steps off what is looked at: this size has not begun to
            // turn any nearer than that.
            const std::int32_t below = (reach + (world::kLevelStep * ground.drawn.block)) / 2;
            far_form = render::FarForm{
                .round = seen(looked_at),
                .from = std::max(cells(reach) * kFarFrom, cells(below)),
                .to = cells(reach - (world::kLevelStep * ground.drawn.block)),
                // A share of a corner's far shift is a block of the next
                // size: see client/map_mesh.cpp.
                .shift = cells(2 * ground.drawn.block),
            };
        }
        for (const DungeonMeshes::Tile& tile : ground.tiles) {
            view.ground.push_back(
                placed({.mesh = tile.mesh, .origin = tile.corner, .shown = 1.0F}));
            view.ground.back().far_form = far_form;
        }
    }
    view.others = others;
    view.whole = whole;
    return view;
}

// The ground that what is drawn of it is the surface of, as a cut needs it.
void bury(const DungeonMeshes& meshes, const world::Position& measured_from, render::View& view) {
    for (const DungeonMeshes::Placed& ground : meshes.buried) {
        view.buried.push_back({
            .mesh = ground.mesh,
            .transform = render::transform(
                to_render(world::from_to(measured_from, world::position_of(ground.origin))), {},
                {1.0F, 1.0F, 1.0F}),
            .color = {},
            .far_form = {},
            .shown = ground.shown,
        });
    }
}

} // namespace

render::View view_into(const world::Dungeon& dungeon, const DungeonMeshes& meshes, Place place,
                       const world::Position& eye, const world::Position& looked_at,
                       const world::Position& measured_from,
                       const std::vector<render::Instance>& others,
                       const std::vector<render::Instance>& whole) {
    render::View view = everything(meshes, looked_at, measured_from, others, whole);
    // A camera inside the place it looks into needs nothing taken away, and
    // nor does one in the open air that looks into a place inside it.
    const world::Space& into = place ? dungeon.spaces[*place] : dungeon.sky;
    const bool within = place && world::open_to_sky(dungeon, *place);
    // Over a land, the open air is declared as everywhere, and a camera is
    // out of it only in the ground. A room or a trench under the ground is a
    // hollow in it, not ground.
    const bool buried = dungeon.land && world::in_ground(*dungeon.land, meshes.round, eye);
    if (place && world::inside(into, eye)) {
        return view;
    }
    if (world::inside(into, eye) || (within && world::inside(dungeon.sky, eye) && !buried)) {
        // A camera in the ground that looks into the open air sees nothing
        // of it.
        if (buried) {
            view.inside = kDark;
        }
        return view;
    }
    bury(meshes, measured_from, view);
    render::Cut cut{.into = {}, .face = kDark, .beyond = std::nullopt};
    for (const world::Box& box : into.boxes) {
        const render::Vec3 low =
            to_render(world::from_to(measured_from, world::position_of(box.low)));
        cut.into.push_back({.low = low, .high = low + to_render(world::to_metres(box.size))});
    }
    view.cut = std::move(cut);
    return view;
}

render::View view_beyond(const DungeonMeshes& meshes, const render::Cut::Plane& plane,
                         const world::Position& looked_at, const world::Position& measured_from,
                         const std::vector<render::Instance>& others) {
    render::View view = everything(meshes, looked_at, measured_from, others, {});
    bury(meshes, measured_from, view);
    view.cut = render::Cut{.into = {}, .face = kDark, .beyond = plane};
    return view;
}

} // namespace view
