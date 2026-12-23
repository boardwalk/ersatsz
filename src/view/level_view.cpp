#include "view/level_view.h"

#include "land/land.h"
#include "view/land_mesh.h"
#include "view/piece_mesh.h"
#include "view/place_mesh.h"
#include "work/work.h"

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
    land::LandLevel inner;
    for (std::int32_t level = 0; level < land.levels; ++level) {
        const land::LandLevel drawn = land::land_level(land, level, round);
        std::vector<world::Cell>& of_level = tiles[static_cast<std::size_t>(level)];
        if (land.levels == 1) {
            of_level.emplace_back(drawn.x, land.center.y, drawn.z);
            break;
        }
        const std::int32_t tile = land::kLandTile * drawn.block;
        const std::int32_t hole = level > 0 ? inner.blocks * inner.block : 0;
        for (std::int32_t x = drawn.x; x < drawn.x + (drawn.blocks * drawn.block); x += tile) {
            for (std::int32_t z = drawn.z; z < drawn.z + (drawn.blocks * drawn.block); z += tile) {
                const bool in_hole =
                    x >= inner.x && x < inner.x + hole && z >= inner.z && z < inner.z + hole;
                if (!in_hole) {
                    of_level.emplace_back(x, land.center.y, z);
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
    const land::LandLevel drawn = land::land_level(land, level, land.center);
    const bool alone = land.levels == 1;
    const LandPatch patch{
        .land = land,
        .x = wanted.corner.x,
        .z = wanted.corner.z,
        .blocks = alone ? drawn.blocks : land::kLandTile,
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
std::vector<LevelMeshes::Made> make_some(const world::Land& land, std::span<const Wanted> wanted) {
    std::vector<LevelMeshes::Made> made;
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
std::vector<work::Task<std::vector<LevelMeshes::Made>>>
start_tiles(const std::shared_ptr<const world::Land>& land,
            const std::shared_ptr<const std::vector<Wanted>>& wanted, std::size_t kept) {
    const std::size_t count = wanted->size() - kept;
    const std::size_t parts =
        std::clamp<std::size_t>(count / 4, count == 0 ? 0 : 1, work::count_threads());
    std::vector<work::Task<std::vector<LevelMeshes::Made>>> making;
    making.reserve(parts);
    for (std::size_t part = 0; part < parts; ++part) {
        const std::size_t first = kept + (count * part / parts);
        const std::size_t end = kept + (count * (part + 1) / parts);
        making.push_back(work::start_task([land, wanted, first, end] {
            return make_some(*land, std::span(*wanted).subspan(first, end - first));
        }));
    }
    return making;
}

// The tiles that were being made, all of them, waited for if need be.
std::vector<LevelMeshes::Made>
gathered(std::vector<work::Task<std::vector<LevelMeshes::Made>>>& parts) {
    std::vector<LevelMeshes::Made> made;
    for (work::Task<std::vector<LevelMeshes::Made>>& part : parts) {
        std::vector<LevelMeshes::Made> some = part.take();
        std::ranges::move(some, std::back_inserter(made));
    }
    return made;
}

// The meshes of tiles, made now: aside, on as many threads as there are
// for it, and a share of them here meanwhile.
std::vector<LevelMeshes::Made> make_tiles(const world::Land& land,
                                          const std::vector<Wanted>& wanted) {
    // A few are sooner made here than handed out.
    const std::size_t here =
        wanted.size() < 8 ? wanted.size() : wanted.size() / (work::count_threads() + 1);
    std::vector<work::Task<std::vector<LevelMeshes::Made>>> parts =
        start_tiles(std::make_shared<const world::Land>(land),
                    std::make_shared<const std::vector<Wanted>>(wanted), here);
    std::vector<LevelMeshes::Made> made = make_some(land, std::span(wanted).first(here));
    std::ranges::move(gathered(parts), std::back_inserter(made));
    return made;
}

// The tiles of a land drawn round `round` that are not among `drawn`, nor
// among those that other views have made, in `pool`, if there is one.
std::vector<Wanted> missing(const world::Land& land, world::Cell round,
                            const std::vector<LevelMeshes::Ground>& drawn,
                            const LandPool* pool = nullptr) {
    const std::vector<std::vector<world::Cell>> tiles = land_tiles(land, round);
    std::vector<Wanted> wanted;
    for (std::size_t level = 0; level < tiles.size(); ++level) {
        std::set<world::Cell> have;
        if (level < drawn.size()) {
            for (const LevelMeshes::Tile& tile : drawn[level].tiles) {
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

// The instance that draws a tile in `views`.
render::Instance tile_instance(std::size_t level, world::Cell corner, render::MeshId mesh,
                               std::uint32_t views) {
    const world::Position at = world::make_position(corner);
    const Anchor anchor = anchor_of(at);
    return {
        .mesh = mesh,
        .group = render::Group::Scenery,
        .views = views,
        .at = anchor.at,
        .transform = render::transform(to_render(world::get_offset(anchor.from, at)), {},
                                       {1.0F, 1.0F, 1.0F}),
        .color = {},
        .ring = static_cast<std::uint32_t>(level),
    };
}

// A view gives up a tile it drew: its mesh is spare, and it is no longer
// drawn, once no other view draws it either.
void give_up(render::Renderer& renderer, LevelMeshes& meshes, std::size_t level,
             const LevelMeshes::Tile& tile) {
    if (!meshes.pool) {
        renderer.take_out(tile.instance);
        meshes.ground.at(level).spare.push_back(tile.mesh);
        return;
    }
    const auto shared = meshes.pool->tiles.find({level, tile.corner});
    if (shared == meshes.pool->tiles.end()) {
        return;
    }
    LandPool::Tile& pooled = shared->second;
    pooled.seen_by &= ~meshes.views;
    if (--pooled.views == 0) {
        renderer.take_out(pooled.instance);
        meshes.pool->spare.push_back(pooled.mesh);
        meshes.pool->tiles.erase(shared);
        return;
    }
    renderer.change(pooled.instance,
                    tile_instance(level, tile.corner, pooled.mesh, pooled.seen_by));
}

// A view takes a tile to draw: the mesh another view has made of it, if
// they share their tiles and one has; or else one made of `made`, a mesh
// that is spare if there is one.
void take(render::Renderer& renderer, LevelMeshes& meshes, std::size_t level, world::Cell corner,
          render::PackedMesh made) {
    LevelMeshes::Ground& ground = meshes.ground.at(level);
    LandPool* pool = meshes.pool.get();
    if (pool != nullptr) {
        const auto shared = pool->tiles.find({level, corner});
        if (shared != pool->tiles.end()) {
            LandPool::Tile& pooled = shared->second;
            pooled.views += 1;
            pooled.seen_by |= meshes.views;
            renderer.change(pooled.instance,
                            tile_instance(level, corner, pooled.mesh, pooled.seen_by));
            ground.tiles.push_back(
                {.corner = corner, .mesh = pooled.mesh, .instance = pooled.instance});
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
    const render::InstanceId instance =
        renderer.put(tile_instance(level, corner, mesh, meshes.views));
    if (pool != nullptr) {
        pool->tiles[{level, corner}] = {
            .mesh = mesh,
            .instance = instance,
            .views = 1,
            .seen_by = meshes.views,
        };
    }
    ground.tiles.push_back({.corner = corner, .mesh = mesh, .instance = instance});
}

// The first part of having the land be drawn round `round`: the tiles that
// are no longer part of it give up their meshes.
void give_up_others(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
                    world::Cell round) {
    const std::vector<std::vector<world::Cell>> tiles = land_tiles(land, round);
    meshes.ground.resize(tiles.size());
    for (std::size_t level = 0; level < tiles.size(); ++level) {
        LevelMeshes::Ground& ground = meshes.ground[level];
        ground.drawn = land::land_level(land, static_cast<std::int32_t>(level), round);
        const std::set<world::Cell> wanted(tiles[level].begin(), tiles[level].end());
        std::vector<LevelMeshes::Tile> kept;
        for (const LevelMeshes::Tile& tile : ground.tiles) {
            if (wanted.contains(tile.corner)) {
                kept.push_back(tile);
            } else {
                give_up(renderer, meshes, level, tile);
            }
        }
        meshes.ground[level].tiles = std::move(kept);
    }
}

// The last part, once the tiles that were made have been taken: the tiles
// that were not made because another view had them, when it was asked what
// was missing. Its mesh is taken; or if it has given the tile up since, the
// tile is made now.
void take_shared(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
                 world::Cell round) {
    const std::vector<std::vector<world::Cell>> tiles = land_tiles(land, round);
    for (std::size_t level = 0; meshes.pool && level < tiles.size(); ++level) {
        std::set<world::Cell> have;
        for (const LevelMeshes::Tile& tile : meshes.ground[level].tiles) {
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
void put_in_place(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
                  world::Cell round, std::vector<LevelMeshes::Made> made) {
    give_up_others(renderer, land, meshes, round);
    for (LevelMeshes::Made& tile : made) {
        take(renderer, meshes, tile.level, tile.corner, std::move(tile.mesh));
    }
    take_shared(renderer, land, meshes, round);
}

// Has all of a land's surface drawn round `round`, at once: every tile, a
// few hundred at a time, so that not all of them are held as they were made
// at once.
void bring_land(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
                world::Cell round) {
    const std::vector<Wanted> all = missing(land, round, meshes.ground, meshes.pool.get());
    constexpr std::size_t kAtATime = 512;
    give_up_others(renderer, land, meshes, round);
    for (std::size_t first = 0; first < all.size(); first += kAtATime) {
        const std::size_t end = std::min(all.size(), first + kAtATime);
        for (LevelMeshes::Made& tile :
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

// Has the renderer take meshes.
std::vector<render::MeshId> add_all(render::Renderer& renderer,
                                    const std::vector<render::MeshData>& meshes) {
    std::vector<render::MeshId> ids;
    ids.reserve(meshes.size());
    for (const render::MeshData& mesh : meshes) {
        ids.push_back(renderer.add_mesh(mesh));
    }
    return ids;
}

// The cell that pieces are measured from when drawn: the corner of the
// chunk the first of them is in.
world::Cell origin_of(const std::vector<world::Piece>& pieces) {
    return pieces.empty() ? world::Cell(0, 0, 0)
                          : world::get_chunk(world::get_cell(pieces.front().position));
}

// Makes again, at once, every tile of a land's surface that is drawn and
// has any of a box under it, seen from above.
void remake_tiles(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
                  const world::Box& over) {
    for (std::size_t level = 0; level < meshes.ground.size(); ++level) {
        const LevelMeshes::Ground& ground = meshes.ground[level];
        const std::int32_t across = land.levels == 1 ? ground.drawn.blocks * ground.drawn.block
                                                     : land::kLandTile * ground.drawn.block;
        for (const LevelMeshes::Tile& tile : ground.tiles) {
            if (tile.corner.x < over.low.x + over.size.x && over.low.x < tile.corner.x + across &&
                tile.corner.z < over.low.z + over.size.z && over.low.z < tile.corner.z + across) {
                const Wanted wanted{.level = level, .corner = tile.corner};
                renderer.replace_mesh(tile.mesh, make_tile(land, wanted));
            }
        }
    }
}

} // namespace

LevelMeshes add_meshes(render::Renderer& renderer, const world::Level& level, std::uint32_t views) {
    LevelMeshes meshes = add_piece_meshes(renderer, level);
    meshes.views = views;
    if (level.land) {
        bring_land(renderer, *level.land, meshes, level.land->center);
    }
    return meshes;
}

LevelMeshes share_meshes(render::Renderer& renderer, const world::Level& level,
                         const LevelMeshes& pieces, std::shared_ptr<LandPool> pool,
                         world::Cell round, std::uint32_t views) {
    LevelMeshes meshes{
        .pieces = pieces.pieces,
        .ground = {},
        .round = round,
        .making = {},
        .pool = std::move(pool),
        .views = views,
    };
    if (level.land) {
        bring_land(renderer, *level.land, meshes, round);
    }
    return meshes;
}

void release_land(render::Renderer& renderer, LevelMeshes& meshes) {
    // What was being made is not wanted.
    meshes.making.reset();
    for (std::size_t level = 0; level < meshes.ground.size(); ++level) {
        for (const LevelMeshes::Tile& tile : meshes.ground[level].tiles) {
            give_up(renderer, meshes, level, tile);
        }
        meshes.ground[level].tiles.clear();
    }
}

LevelMeshes add_piece_meshes(render::Renderer& renderer, const world::Level& level) {
    const world::Cell origin = origin_of(level.pieces);
    if (!level.land) {
        const LevelMeshes::Placed pieces{
            .meshes = add_all(renderer, piece_meshes(level.pieces, origin)),
            .places = add_all(renderer, place_meshes(level, origin)),
            .origin = origin,
        };
        return {
            .pieces = {pieces},
            .ground = {},
            .round = {},
            .making = {},
            .pool = {},
            .views = 0,
        };
    }
    // The blocks of ground are stood on, and what is drawn of the ground is
    // the land's surface, in blocks that double in size with each level out.
    const world::Land& land = *level.land;
    const auto split = level.pieces.begin() + static_cast<std::ptrdiff_t>(land.ground_piece_count);
    const LevelMeshes::Placed pieces{
        .meshes = add_all(renderer, piece_meshes({split, level.pieces.end()}, origin)),
        .places = add_all(renderer, place_meshes(level, origin)),
        .origin = origin,
    };
    return {
        .pieces = {pieces},
        .ground = {},
        .round = land.center,
        .making = {},
        .pool = {},
        .views = 0,
    };
}

SiteMade make_site(const world::Level& site) {
    const world::Cell origin = origin_of(site.pieces);
    SiteMade made{.origin = origin, .pieces = {}, .places = {}};
    for (const render::MeshData& mesh : piece_meshes(site.pieces, origin)) {
        made.pieces.push_back(render::pack(mesh));
    }
    for (const render::MeshData& mesh : place_meshes(site, origin)) {
        made.places.push_back(render::pack(mesh));
    }
    return made;
}

void remake_land(render::Renderer& renderer, const world::Level& level,
                 std::span<LevelMeshes* const> views, const world::Box& over) {
    if (!level.land) {
        return;
    }
    const world::Land& land = *level.land;
    // Each mesh once, however many of the views draw its tile.
    std::set<std::uint32_t> remade;
    for (LevelMeshes* meshes : views) {
        for (std::size_t level_of = 0; level_of < meshes->ground.size(); ++level_of) {
            const LevelMeshes::Ground& ground = meshes->ground[level_of];
            const std::int32_t across = land.levels == 1 ? ground.drawn.blocks * ground.drawn.block
                                                         : land::kLandTile * ground.drawn.block;
            for (const LevelMeshes::Tile& tile : ground.tiles) {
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

void follow_land(render::Renderer& renderer, const world::Level& level, LevelMeshes& meshes,
                 world::Cell focus, bool at_once) {
    if (!level.land || level.land->levels < 2) {
        return;
    }
    const world::Land land = *level.land;
    // What was being made is put in place once it is all made and the frame
    // has room for it; and whatever has been cut out of the land since it
    // was begun is then cut out of it.
    if (meshes.making) {
        if (!at_once && (!std::ranges::all_of(meshes.making->parts, [](const auto& part) {
                return part.is_ready();
            }) || !work::can_begin(kLandWork))) {
            return;
        }
        const work::ItemTimer timed(kLandWork);
        put_in_place(renderer, land, meshes, meshes.making->round, gathered(meshes.making->parts));
        // Over every hole there is now and was not, or was and is not.
        const std::vector<world::Box>& then = meshes.making->holes;
        for (const world::Box& hole : land.holes) {
            if (std::ranges::find(then, hole) == then.end()) {
                remake_tiles(renderer, land, meshes, hole);
            }
        }
        for (const world::Box& hole : then) {
            if (std::ranges::find(land.holes, hole) == land.holes.end()) {
                remake_tiles(renderer, land, meshes, hole);
            }
        }
        meshes.making.reset();
    }
    // If the finest blocks would sit somewhere else round where the camera
    // looks now, the tiles that brings in are made, from there.
    if (land::land_level(land, 0, focus) == land::land_level(land, 0, meshes.round)) {
        return;
    }
    std::vector<Wanted> wanted = missing(land, focus, meshes.ground, meshes.pool.get());
    if (at_once) {
        put_in_place(renderer, land, meshes, focus, make_tiles(land, wanted));
        return;
    }
    meshes.making = LevelMeshes::Making{
        .round = focus,
        .holes = land.holes,
        .parts = start_tiles(std::make_shared<const world::Land>(land),
                             std::make_shared<const std::vector<Wanted>>(std::move(wanted)), 0),
    };
}

namespace {

// How each size of block of the land's surface turns into its far form,
// for a view that looks at `looked_at` and is measured from
// `measured_from`: see render::View::rings.
std::vector<render::FarForm> rings(const LevelMeshes& meshes, const world::Position& looked_at,
                                   const world::Position& measured_from) {
    const auto seen = [&measured_from](const world::Position& position) {
        return to_render(world::get_offset(measured_from, position));
    };
    std::vector<render::FarForm> rings;
    for (std::size_t level = 0; level < meshes.ground.size(); ++level) {
        const LevelMeshes::Ground& ground = meshes.ground[level];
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
            const std::int32_t below = (reach + (land::kLevelStep * ground.drawn.block)) / 2;
            far_form = render::FarForm{
                .round = seen(looked_at),
                .from = std::max(cells(reach) * kFarFrom, cells(below)),
                .to = cells(reach - (land::kLevelStep * ground.drawn.block)),
                // A share of a corner's far shift is a block of the next
                // size: see client/map_mesh.cpp.
                .shift = cells(2 * ground.drawn.block),
            };
        }
        rings.push_back(far_form.value_or(render::FarForm{}));
    }
    return rings;
}

} // namespace

render::View view_of(const LevelMeshes& meshes, const world::Position& looked_at,
                     const world::Position& measured_from, std::uint32_t seen,
                     std::optional<render::View::Plane> beyond) {
    return {
        .seen = seen,
        .rings = rings(meshes, looked_at, measured_from),
        .beyond = beyond,
    };
}

Anchor anchor_of(const world::Position& position) {
    return {
        .at =
            {
                std::int64_t{position.sector.x} * world::kSectorSize,
                std::int64_t{position.sector.y} * world::kSectorSize,
                std::int64_t{position.sector.z} * world::kSectorSize,
            },
        .from = world::make_position(world::get_first_cell(position.sector)),
    };
}

Kept::~Kept() {
    clear();
}

Kept::Kept(Kept&& other) noexcept
    : renderer_(other.renderer_), group_(other.group_), views_(other.views_),
      ids_(std::move(other.ids_)) {
    other.ids_.clear();
}

Kept& Kept::operator=(Kept&& other) noexcept {
    if (this != &other) {
        clear();
        renderer_ = other.renderer_;
        group_ = other.group_;
        views_ = other.views_;
        ids_ = std::move(other.ids_);
        other.ids_.clear();
    }
    return *this;
}

void Kept::keep(std::vector<render::Instance> instances) {
    for (std::size_t i = 0; i < instances.size(); ++i) {
        render::Instance& instance = instances[i];
        instance.group = group_;
        instance.views = views_;
        if (i < ids_.size()) {
            renderer_->change(ids_[i], instance);
        } else {
            ids_.push_back(renderer_->put(instance));
        }
    }
    while (ids_.size() > instances.size()) {
        renderer_->take_out(ids_.back());
        ids_.pop_back();
    }
}

void Kept::clear() noexcept {
    for (const render::InstanceId id : ids_) {
        renderer_->take_out(id);
    }
    ids_.clear();
}

namespace {

// Each mesh of `placed` as an instance: its pieces' meshes, or with
// `places` its places'.
std::vector<render::Instance> instances_of(const std::vector<LevelMeshes::Placed>& placed,
                                           bool places) {
    std::vector<render::Instance> instances;
    for (const LevelMeshes::Placed& what : placed) {
        const world::Position at = world::make_position(what.origin);
        const Anchor anchor = anchor_of(at);
        const render::Mat4 transform = render::transform(
            to_render(world::get_offset(anchor.from, at)), {}, {1.0F, 1.0F, 1.0F});
        for (const render::MeshId mesh : places ? what.places : what.meshes) {
            instances.push_back({
                .mesh = mesh,
                .group = render::Group::Scenery,
                .views = 0,
                .at = anchor.at,
                .transform = transform,
                .color = {},
                .ring = std::nullopt,
                .shown = what.shown,
            });
        }
    }
    return instances;
}

} // namespace

std::vector<render::Instance> piece_instances(const LevelMeshes& meshes) {
    return instances_of(meshes.pieces, false);
}

std::vector<render::Instance> place_instances(const LevelMeshes& meshes) {
    return instances_of(meshes.pieces, true);
}

} // namespace view
