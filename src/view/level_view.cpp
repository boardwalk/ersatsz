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

render::Vec3 convert_to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

// The change to the far form starts at this part of the distance to the edge.
constexpr float kFarFormStart = 0.625F;

// `corner` is the north-west one.
struct TileKey {
    std::size_t level = 0;
    world::Cell corner;
};

} // namespace

std::vector<std::vector<world::Cell>> choose_land_tiles(const world::Land& land,
                                                        world::Cell center) {
    std::vector<std::vector<world::Cell>> tiles(static_cast<std::size_t>(land.levels));
    land::LandLevel inner;
    for (std::int32_t level = 0; level < land.levels; ++level) {
        const land::LandLevel drawn = land::get_level_area(land, level, center);
        std::vector<world::Cell>& of_level = tiles[static_cast<std::size_t>(level)];
        if (land.levels == 1) {
            of_level.emplace_back(drawn.x, land.center.y, drawn.z);
            break;
        }
        const std::int32_t tile = land::kLandTile * drawn.block_size;
        const std::int32_t hole = level > 0 ? inner.block_count * inner.block_size : 0;
        for (std::int32_t x = drawn.x; x < drawn.x + (drawn.block_count * drawn.block_size);
             x += tile) {
            for (std::int32_t z = drawn.z; z < drawn.z + (drawn.block_count * drawn.block_size);
                 z += tile) {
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

render::MeshData make_tile(const world::Land& land, const TileKey& wanted) {
    const auto level = static_cast<std::int32_t>(wanted.level);
    const land::LandLevel drawn = land::get_level_area(land, level, land.center);
    const bool is_only_level = land.levels == 1;
    const LandPatch patch{
        .land = land,
        .x = wanted.corner.x,
        .z = wanted.corner.z,
        .block_count = is_only_level ? drawn.block_count : land::kLandTile,
        .block_size = drawn.block_size,
        .has_far_form = level + 1 < land.levels,
        .has_neighbours = !is_only_level,
        // With distance, hollows would open and close as the block size
        // changes.
        .has_hollows = level == 0,
        .bottom = is_only_level ? std::optional(land.bottom) : std::nullopt,
    };
    return make_land_mesh(patch, wanted.corner);
}

} // namespace

render::MeshData make_land_tile(const world::Land& land, std::size_t level, world::Cell corner) {
    return make_tile(land, {.level = level, .corner = corner});
}

namespace {

const work::Kind kLandWork("view.land");

std::vector<LevelMeshes::FinishedTile> make_tiles_here(const world::Land& land,
                                                       std::span<const TileKey> wanted) {
    std::vector<LevelMeshes::FinishedTile> finished;
    finished.reserve(wanted.size());
    for (const TileKey& tile : wanted) {
        finished.push_back({
            .level = tile.level,
            .corner = tile.corner,
            .mesh = render::pack_mesh(make_tile(land, tile)),
        });
    }
    return finished;
}

std::vector<work::Task<std::vector<LevelMeshes::FinishedTile>>>
// Leaves the first `kept` tiles to the caller. At least four tiles go in each
// task.
start_making_tiles(const std::shared_ptr<const world::Land>& land,
                   const std::shared_ptr<const std::vector<TileKey>>& wanted, std::size_t kept) {
    const std::size_t count = wanted->size() - kept;
    const std::size_t parts =
        std::clamp<std::size_t>(count / 4, count == 0 ? 0 : 1, work::count_threads());
    std::vector<work::Task<std::vector<LevelMeshes::FinishedTile>>> making;
    making.reserve(parts);
    for (std::size_t part = 0; part < parts; ++part) {
        const std::size_t first = kept + (count * part / parts);
        const std::size_t end = kept + (count * (part + 1) / parts);
        making.push_back(work::start_task([land, wanted, first, end] {
            return make_tiles_here(*land, std::span(*wanted).subspan(first, end - first));
        }));
    }
    return making;
}

std::vector<LevelMeshes::FinishedTile>
wait_for_tiles(std::vector<work::Task<std::vector<LevelMeshes::FinishedTile>>>& parts) {
    std::vector<LevelMeshes::FinishedTile> finished;
    for (work::Task<std::vector<LevelMeshes::FinishedTile>>& part : parts) {
        std::vector<LevelMeshes::FinishedTile> some = part.take();
        std::ranges::move(some, std::back_inserter(finished));
    }
    return finished;
}

// Uses all threads, including this one.
std::vector<LevelMeshes::FinishedTile> make_tiles(const world::Land& land,
                                                  const std::vector<TileKey>& wanted) {
    const std::size_t own_count =
        wanted.size() < 8 ? wanted.size() : wanted.size() / (work::count_threads() + 1);
    std::vector<work::Task<std::vector<LevelMeshes::FinishedTile>>> parts =
        start_making_tiles(std::make_shared<const world::Land>(land),
                           std::make_shared<const std::vector<TileKey>>(wanted), own_count);
    std::vector<LevelMeshes::FinishedTile> finished =
        make_tiles_here(land, std::span(wanted).first(own_count));
    std::ranges::move(wait_for_tiles(parts), std::back_inserter(finished));
    return finished;
}

// Leaves out tiles that the pool has.
std::vector<TileKey> find_missing_tiles(const world::Land& land, world::Cell center,
                                        const std::vector<LevelMeshes::GroundLevel>& drawn,
                                        const LandPool* pool = nullptr) {
    const std::vector<std::vector<world::Cell>> tiles = choose_land_tiles(land, center);
    std::vector<TileKey> wanted;
    for (std::size_t level = 0; level < tiles.size(); ++level) {
        std::set<world::Cell> existing;
        if (level < drawn.size()) {
            for (const LevelMeshes::Tile& tile : drawn[level].tiles) {
                existing.insert(tile.corner);
            }
        }
        for (const world::Cell corner : tiles[level]) {
            if (!existing.contains(corner) &&
                (pool == nullptr || !pool->tiles.contains({level, corner}))) {
                wanted.push_back({.level = level, .corner = corner});
            }
        }
    }
    return wanted;
}

render::Instance make_tile_instance(std::size_t level, world::Cell corner, render::MeshId mesh,
                                    std::uint32_t views) {
    const world::Position at = world::make_position(corner);
    const Anchor anchor = get_anchor(at);
    return {
        .mesh = mesh,
        .group = render::Group::Scenery,
        .views = views,
        .origin = anchor.corner,
        .transform = render::make_transform(convert_to_render(world::get_offset(anchor.from, at)),
                                            {}, {1.0F, 1.0F, 1.0F}),
        .color = {},
        .ring = static_cast<std::uint32_t>(level),
    };
}

// A shared tile stays as long as another view uses it.
void release_tile(render::Renderer& renderer, LevelMeshes& meshes, std::size_t level,
                  const LevelMeshes::Tile& tile) {
    if (!meshes.pool) {
        renderer.remove_instance(tile.instance);
        meshes.ground_levels.at(level).free_meshes.push_back(tile.mesh);
        return;
    }
    const auto shared = meshes.pool->tiles.find({level, tile.corner});
    if (shared == meshes.pool->tiles.end()) {
        return;
    }
    LandPool::Tile& pooled = shared->second;
    pooled.view_mask &= ~meshes.views;
    if (--pooled.view_count == 0) {
        renderer.remove_instance(pooled.instance);
        meshes.pool->free_meshes.push_back(pooled.mesh);
        meshes.pool->tiles.erase(shared);
        return;
    }
    renderer.update_instance(pooled.instance,
                             make_tile_instance(level, tile.corner, pooled.mesh, pooled.view_mask));
}

// Uses the pool's tile if it has one, and otherwise `finished`.
void add_tile(render::Renderer& renderer, LevelMeshes& meshes, std::size_t level,
              world::Cell corner, render::PackedMesh finished) {
    LevelMeshes::GroundLevel& ground = meshes.ground_levels.at(level);
    LandPool* pool = meshes.pool.get();
    if (pool != nullptr) {
        const auto shared = pool->tiles.find({level, corner});
        if (shared != pool->tiles.end()) {
            LandPool::Tile& pooled = shared->second;
            pooled.view_count += 1;
            pooled.view_mask |= meshes.views;
            renderer.update_instance(
                pooled.instance, make_tile_instance(level, corner, pooled.mesh, pooled.view_mask));
            ground.tiles.push_back(
                {.corner = corner, .mesh = pooled.mesh, .instance = pooled.instance});
            return;
        }
    }
    std::vector<render::MeshId>& spare = pool != nullptr ? pool->free_meshes : ground.free_meshes;
    render::MeshId mesh;
    if (spare.empty()) {
        mesh = renderer.add_mesh(std::move(finished));
    } else {
        mesh = spare.back();
        spare.pop_back();
        renderer.replace_mesh(mesh, std::move(finished));
    }
    const render::InstanceId instance =
        renderer.add_instance(make_tile_instance(level, corner, mesh, meshes.views));
    if (pool != nullptr) {
        pool->tiles[{level, corner}] = {
            .mesh = mesh,
            .instance = instance,
            .view_count = 1,
            .view_mask = meshes.views,
        };
    }
    ground.tiles.push_back({.corner = corner, .mesh = mesh, .instance = instance});
}

void release_old_tiles(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
                       world::Cell center) {
    const std::vector<std::vector<world::Cell>> tiles = choose_land_tiles(land, center);
    meshes.ground_levels.resize(tiles.size());
    for (std::size_t level = 0; level < tiles.size(); ++level) {
        LevelMeshes::GroundLevel& ground = meshes.ground_levels[level];
        ground.area = land::get_level_area(land, static_cast<std::int32_t>(level), center);
        const std::set<world::Cell> wanted(tiles[level].begin(), tiles[level].end());
        std::vector<LevelMeshes::Tile> kept;
        for (const LevelMeshes::Tile& tile : ground.tiles) {
            if (wanted.contains(tile.corner)) {
                kept.push_back(tile);
            } else {
                release_tile(renderer, meshes, level, tile);
            }
        }
        meshes.ground_levels[level].tiles = std::move(kept);
    }
}

// Adds the tiles that another view had. If it has released one since, makes it
// now.
void add_shared_tiles(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
                      world::Cell center) {
    const std::vector<std::vector<world::Cell>> tiles = choose_land_tiles(land, center);
    for (std::size_t level = 0; meshes.pool && level < tiles.size(); ++level) {
        std::set<world::Cell> existing;
        for (const LevelMeshes::Tile& tile : meshes.ground_levels[level].tiles) {
            existing.insert(tile.corner);
        }
        for (const world::Cell corner : tiles[level]) {
            if (existing.contains(corner)) {
                continue;
            }
            const bool shared = meshes.pool->tiles.contains({level, corner});
            add_tile(renderer, meshes, level, corner,
                     shared ? render::PackedMesh{}
                            : render::pack_mesh(
                                  make_tile(land, TileKey{.level = level, .corner = corner})));
        }
    }
    meshes.center = center;
}

void replace_tiles(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
                   world::Cell center, std::vector<LevelMeshes::FinishedTile> finished) {
    release_old_tiles(renderer, land, meshes, center);
    for (LevelMeshes::FinishedTile& tile : finished) {
        add_tile(renderer, meshes, tile.level, tile.corner, std::move(tile.mesh));
    }
    add_shared_tiles(renderer, land, meshes, center);
}

// Works in batches to save memory.
void move_land(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
               world::Cell center) {
    const std::vector<TileKey> all =
        find_missing_tiles(land, center, meshes.ground_levels, meshes.pool.get());
    constexpr std::size_t kBatchSize = 512;
    release_old_tiles(renderer, land, meshes, center);
    for (std::size_t first = 0; first < all.size(); first += kBatchSize) {
        const std::size_t end = std::min(all.size(), first + kBatchSize);
        for (LevelMeshes::FinishedTile& tile :
             make_tiles(land, {all.begin() + static_cast<std::ptrdiff_t>(first),
                               all.begin() + static_cast<std::ptrdiff_t>(end)})) {
            add_tile(renderer, meshes, tile.level, tile.corner, std::move(tile.mesh));
        }
    }
    // Must come last, or the remaining tiles would be made one at a time.
    add_shared_tiles(renderer, land, meshes, center);
}

} // namespace

namespace {

std::vector<render::MeshId> add_meshes(render::Renderer& renderer,
                                       const std::vector<render::MeshData>& meshes) {
    std::vector<render::MeshId> ids;
    ids.reserve(meshes.size());
    for (const render::MeshData& mesh : meshes) {
        ids.push_back(renderer.add_mesh(mesh));
    }
    return ids;
}

// The corner of the first piece's chunk.
world::Cell get_origin(const std::vector<world::Piece>& pieces) {
    return pieces.empty() ? world::Cell(0, 0, 0)
                          : world::get_chunk(world::get_cell(pieces.front().position));
}

void rebuild_tiles(render::Renderer& renderer, const world::Land& land, LevelMeshes& meshes,
                   const world::Box& area) {
    for (std::size_t level = 0; level < meshes.ground_levels.size(); ++level) {
        const LevelMeshes::GroundLevel& ground = meshes.ground_levels[level];
        const std::int32_t width = land.levels == 1
                                       ? ground.area.block_count * ground.area.block_size
                                       : land::kLandTile * ground.area.block_size;
        for (const LevelMeshes::Tile& tile : ground.tiles) {
            if (tile.corner.x < area.low.x + area.size.x && area.low.x < tile.corner.x + width &&
                tile.corner.z < area.low.z + area.size.z && area.low.z < tile.corner.z + width) {
                const TileKey wanted{.level = level, .corner = tile.corner};
                renderer.replace_mesh(tile.mesh, make_tile(land, wanted));
            }
        }
    }
}

} // namespace

LevelMeshes add_level_meshes(render::Renderer& renderer, const world::Level& level,
                             std::uint32_t views) {
    LevelMeshes meshes = add_piece_meshes(renderer, level);
    meshes.views = views;
    if (level.land) {
        move_land(renderer, *level.land, meshes, level.land->center);
    }
    return meshes;
}

LevelMeshes add_view_meshes(render::Renderer& renderer, const world::Level& level,
                            const LevelMeshes& pieces, std::shared_ptr<LandPool> pool,
                            world::Cell center, std::uint32_t views) {
    LevelMeshes meshes{
        .pieces = pieces.pieces,
        .ground_levels = {},
        .center = center,
        .pending = {},
        .pool = std::move(pool),
        .views = views,
    };
    if (level.land) {
        move_land(renderer, *level.land, meshes, center);
    }
    return meshes;
}

void release_land(render::Renderer& renderer, LevelMeshes& meshes) {
    meshes.pending.reset();
    for (std::size_t level = 0; level < meshes.ground_levels.size(); ++level) {
        for (const LevelMeshes::Tile& tile : meshes.ground_levels[level].tiles) {
            release_tile(renderer, meshes, level, tile);
        }
        meshes.ground_levels[level].tiles.clear();
    }
}

LevelMeshes add_piece_meshes(render::Renderer& renderer, const world::Level& level) {
    const world::Cell origin = get_origin(level.pieces);
    if (!level.land) {
        const LevelMeshes::PieceGroup pieces{
            .meshes = add_meshes(renderer, make_piece_meshes(level.pieces, origin)),
            .place_meshes = add_meshes(renderer, make_place_meshes(level, origin)),
            .origin = origin,
        };
        return {
            .pieces = {pieces},
            .ground_levels = {},
            .center = {},
            .pending = {},
            .pool = {},
            .views = 0,
        };
    }
    const world::Land& land = *level.land;
    const auto split = level.pieces.begin() + static_cast<std::ptrdiff_t>(land.ground_piece_count);
    const LevelMeshes::PieceGroup pieces{
        .meshes = add_meshes(renderer, make_piece_meshes({split, level.pieces.end()}, origin)),
        .place_meshes = add_meshes(renderer, make_place_meshes(level, origin)),
        .origin = origin,
    };
    return {
        .pieces = {pieces},
        .ground_levels = {},
        .center = land.center,
        .pending = {},
        .pool = {},
        .views = 0,
    };
}

SiteMeshes make_site_meshes(const world::Level& site) {
    const world::Cell origin = get_origin(site.pieces);
    SiteMeshes finished{.origin = origin, .pieces = {}, .places = {}};
    for (const render::MeshData& mesh : make_piece_meshes(site.pieces, origin)) {
        finished.pieces.push_back(render::pack_mesh(mesh));
    }
    for (const render::MeshData& mesh : make_place_meshes(site, origin)) {
        finished.places.push_back(render::pack_mesh(mesh));
    }
    return finished;
}

void rebuild_land(render::Renderer& renderer, const world::Level& level,
                  std::span<LevelMeshes* const> views, const world::Box& area) {
    if (!level.land) {
        return;
    }
    const world::Land& land = *level.land;
    std::set<std::uint32_t> remade;
    for (LevelMeshes* meshes : views) {
        for (std::size_t level_index = 0; level_index < meshes->ground_levels.size();
             ++level_index) {
            const LevelMeshes::GroundLevel& ground = meshes->ground_levels[level_index];
            const std::int32_t width = land.levels == 1
                                           ? ground.area.block_count * ground.area.block_size
                                           : land::kLandTile * ground.area.block_size;
            for (const LevelMeshes::Tile& tile : ground.tiles) {
                if (tile.corner.x < area.low.x + area.size.x &&
                    area.low.x < tile.corner.x + width &&
                    tile.corner.z < area.low.z + area.size.z &&
                    area.low.z < tile.corner.z + width && remade.insert(tile.mesh.value).second) {
                    renderer.replace_mesh(
                        tile.mesh,
                        make_tile(land, TileKey{.level = level_index, .corner = tile.corner}));
                }
            }
        }
    }
}

void update_land(render::Renderer& renderer, const world::Level& level, LevelMeshes& meshes,
                 world::Cell focus, bool immediately) {
    if (!level.land || level.land->levels < 2) {
        return;
    }
    const world::Land land = *level.land;
    if (meshes.pending) {
        if (!immediately && (!std::ranges::all_of(meshes.pending->parts, [](const auto& part) {
                return part.is_ready();
            }) || !work::can_begin(kLandWork))) {
            return;
        }
        const work::ItemTimer timed(kLandWork);
        replace_tiles(renderer, land, meshes, meshes.pending->center,
                      wait_for_tiles(meshes.pending->parts));
        // Holes may have changed while the tiles were made.
        const std::vector<world::Box>& old_holes = meshes.pending->holes;
        for (const world::Box& hole : land.holes) {
            if (std::ranges::find(old_holes, hole) == old_holes.end()) {
                rebuild_tiles(renderer, land, meshes, hole);
            }
        }
        for (const world::Box& hole : old_holes) {
            if (std::ranges::find(land.holes, hole) == land.holes.end()) {
                rebuild_tiles(renderer, land, meshes, hole);
            }
        }
        meshes.pending.reset();
    }
    if (land::get_level_area(land, 0, focus) == land::get_level_area(land, 0, meshes.center)) {
        return;
    }
    std::vector<TileKey> wanted =
        find_missing_tiles(land, focus, meshes.ground_levels, meshes.pool.get());
    if (immediately) {
        replace_tiles(renderer, land, meshes, focus, make_tiles(land, wanted));
        return;
    }
    meshes.pending = LevelMeshes::PendingTiles{
        .center = focus,
        .holes = land.holes,
        .parts =
            start_making_tiles(std::make_shared<const world::Land>(land),
                               std::make_shared<const std::vector<TileKey>>(std::move(wanted)), 0),
    };
}

namespace {

// The distances at which each block size changes into the next.
std::vector<render::FarForm> make_rings(const LevelMeshes& meshes, const world::Position& focus,
                                        const world::Position& origin_position) {
    const auto views = [&origin_position](const world::Position& position) {
        return convert_to_render(world::get_offset(origin_position, position));
    };
    std::vector<render::FarForm> rings;
    for (std::size_t level = 0; level < meshes.ground_levels.size(); ++level) {
        const LevelMeshes::GroundLevel& ground = meshes.ground_levels[level];
        std::optional<render::FarForm> far_form;
        if (level + 1 < meshes.ground_levels.size()) {
            const auto cells = [](std::int32_t count) {
                return static_cast<float>(count) * world::kCellSize;
            };
            // The change ends one step before the edge, and starts after the
            // edge of the smaller size.
            const std::int32_t reach = (ground.area.block_count * ground.area.block_size) / 2;
            const std::int32_t below = (reach + (land::kLevelStep * ground.area.block_size)) / 2;
            far_form = render::FarForm{
                .center = views(focus),
                .start = std::max(cells(reach) * kFarFormStart, cells(below)),
                .end = cells(reach - (land::kLevelStep * ground.area.block_size)),
                .shift = cells(2 * ground.area.block_size),
            };
        }
        rings.push_back(far_form.value_or(render::FarForm{}));
    }
    return rings;
}

} // namespace

render::View make_view(const LevelMeshes& meshes, const world::Position& focus,
                       const world::Position& origin_position, std::uint32_t views,
                       std::optional<render::View::Plane> clip_plane) {
    return {
        .view_bit = views,
        .rings = make_rings(meshes, focus, origin_position),
        .clip_plane = clip_plane,
    };
}

Anchor get_anchor(const world::Position& position) {
    return {
        .corner =
            {
                std::int64_t{position.sector.x} * world::kSectorSize,
                std::int64_t{position.sector.y} * world::kSectorSize,
                std::int64_t{position.sector.z} * world::kSectorSize,
            },
        .from = world::make_position(world::get_first_cell(position.sector)),
    };
}

InstanceSet::~InstanceSet() {
    clear();
}

InstanceSet::InstanceSet(InstanceSet&& other) noexcept
    : renderer_(other.renderer_), group_(other.group_), views_(other.views_),
      ids_(std::move(other.ids_)) {
    other.ids_.clear();
}

InstanceSet& InstanceSet::operator=(InstanceSet&& other) noexcept {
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

void InstanceSet::update(std::vector<render::Instance> instances) {
    for (std::size_t i = 0; i < instances.size(); ++i) {
        render::Instance& instance = instances[i];
        instance.group = group_;
        instance.views = views_;
        if (i < ids_.size()) {
            renderer_->update_instance(ids_[i], instance);
        } else {
            ids_.push_back(renderer_->add_instance(instance));
        }
    }
    while (ids_.size() > instances.size()) {
        renderer_->remove_instance(ids_.back());
        ids_.pop_back();
    }
}

void InstanceSet::clear() noexcept {
    for (const render::InstanceId id : ids_) {
        renderer_->remove_instance(id);
    }
    ids_.clear();
}

namespace {

std::vector<render::Instance> make_instances(const std::vector<LevelMeshes::PieceGroup>& placed,
                                             bool use_place_meshes) {
    std::vector<render::Instance> instances;
    for (const LevelMeshes::PieceGroup& group : placed) {
        const world::Position at = world::make_position(group.origin);
        const Anchor anchor = get_anchor(at);
        const render::Mat4 transform = render::make_transform(
            convert_to_render(world::get_offset(anchor.from, at)), {}, {1.0F, 1.0F, 1.0F});
        for (const render::MeshId mesh : use_place_meshes ? group.place_meshes : group.meshes) {
            instances.push_back({
                .mesh = mesh,
                .group = render::Group::Scenery,
                .views = 0,
                .origin = anchor.corner,
                .transform = transform,
                .color = {},
                .ring = std::nullopt,
                .coverage = group.shown,
            });
        }
    }
    return instances;
}

} // namespace

std::vector<render::Instance> make_piece_instances(const LevelMeshes& meshes) {
    return make_instances(meshes.pieces, false);
}

std::vector<render::Instance> make_place_instances(const LevelMeshes& meshes) {
    return make_instances(meshes.pieces, true);
}

} // namespace view
