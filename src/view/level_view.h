#pragma once

#include "land/land.h"
#include "render/renderer.h"
#include "render/scene.h"
#include "sim/ids.h"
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

// Puts a level into the renderer: its pieces, and the land around the camera.
namespace view {

// Returns the corners of the tiles to draw around `center`, for each block
// size.
[[nodiscard]] std::vector<std::vector<world::Cell>> choose_land_tiles(const world::Land& land,
                                                                      world::Cell center);
[[nodiscard]] render::MeshData make_land_tile(const world::Land& land, std::size_t level,
                                              world::Cell corner);

using Place = std::optional<std::size_t>;

// Land tiles that several views share. Tiles are found by level and corner.
struct LandPool {
    struct Tile {
        render::MeshId mesh;
        render::InstanceId instance;
        std::size_t view_count = 0;
        std::uint32_t view_mask = 0;
    };
    std::map<std::pair<std::size_t, world::Cell>, Tile> tiles;
    std::vector<render::MeshId> free_meshes;
};

// Everything the renderer has for one view of a level.
struct LevelMeshes {
    // The pieces of the level or of one place. `place_meshes` are for the map.
    struct PieceGroup {
        std::vector<render::MeshId> meshes;
        std::vector<render::MeshId> place_meshes;
        world::Cell origin;
        std::optional<sim::ObjectId> place = std::nullopt; // its id
        float shown = 1.0F;
    };
    std::vector<PieceGroup> pieces;

    struct Tile {
        world::Cell corner;
        render::MeshId mesh;
        render::InstanceId instance;
    };
    // The land in one block size.
    struct GroundLevel {
        land::LandLevel area;
        std::vector<Tile> tiles;
        std::vector<render::MeshId> free_meshes;
    };
    std::vector<GroundLevel> ground_levels;
    world::Cell center;

    struct FinishedTile {
        std::size_t level = 0;
        world::Cell corner;
        render::PackedMesh mesh;
    };
    // Tiles that are being made for a new centre. `holes` are those of the
    // land when this started.
    struct PendingTiles {
        world::Cell center;
        std::vector<world::Area> holes;
        std::vector<work::Task<std::vector<FinishedTile>>> parts;
    };
    std::optional<PendingTiles> pending;

    // Only set if the land is shared with other views.
    std::shared_ptr<LandPool> pool;
    std::uint32_t views = 0;
};

// The corner of a sector, which positions are relative to when they are drawn.
// `corner` is in whole metres.
struct Anchor {
    std::array<std::int64_t, 3> corner{};
    world::Position from;
};
[[nodiscard]] Anchor get_anchor(const world::Position& position);

// A list of instances that is replaced every frame.
class InstanceSet {
public:
    InstanceSet(render::Renderer& renderer, render::Group group, std::uint32_t views)
        : renderer_(&renderer), group_(group), views_(views) {}
    ~InstanceSet();
    InstanceSet(const InstanceSet&) = delete;
    InstanceSet& operator=(const InstanceSet&) = delete;
    InstanceSet(InstanceSet&& other) noexcept;
    InstanceSet& operator=(InstanceSet&& other) noexcept;

    void update(std::vector<render::Instance> instances);

private:
    void clear() noexcept;

    render::Renderer* renderer_;
    render::Group group_;
    std::uint32_t views_;
    std::vector<render::InstanceId> ids_;
};

[[nodiscard]] std::vector<render::Instance> make_piece_instances(const LevelMeshes& meshes);
[[nodiscard]] std::vector<render::Instance> make_place_instances(const LevelMeshes& meshes);

// `views` are the bits of the views that draw the land.
LevelMeshes add_level_meshes(render::Renderer& renderer, const world::Level& level,
                             std::uint32_t views);

// Leaves out the land.
LevelMeshes add_piece_meshes(render::Renderer& renderer, const world::Level& level);

// For one of several views of a level. Uses the meshes of `pieces`, and shares
// land tiles through `pool`.
LevelMeshes add_view_meshes(render::Renderer& renderer, const world::Level& level,
                            const LevelMeshes& pieces, std::shared_ptr<LandPool> pool,
                            world::Cell center, std::uint32_t views);

void release_land(render::Renderer& renderer, LevelMeshes& meshes);

// Can be made on another thread.
struct PlaceMeshes {
    world::Cell origin;
    std::vector<render::PackedMesh> pieces;
    std::vector<render::PackedMesh> places;
};
[[nodiscard]] PlaceMeshes make_place_meshes(const world::Level& place);

// Rebuilds the tiles that `area` touches, after a hole in the land was added
// or removed.
void rebuild_land(render::Renderer& renderer, const world::Level& level,
                  std::span<LevelMeshes* const> views, const world::Area& area);

// Moves the land with the camera. New tiles are made on other threads and all
// appear at once, unless `immediately` is set.
void update_land(render::Renderer& renderer, const world::Level& level, LevelMeshes& meshes,
                 world::Cell focus, bool immediately);

// Draws only what is behind `clip_plane`, for views through doorways.
[[nodiscard]] render::View make_view(const LevelMeshes& meshes, const world::Position& focus,
                                     const world::Position& origin_position, std::uint32_t views,
                                     std::optional<render::View::Plane> clip_plane = std::nullopt);

} // namespace view
