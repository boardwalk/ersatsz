#pragma once

#include "land/map_land.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <array>
#include <cstdint>
#include <vector>

namespace land {

// The trial land is invented ground to try shapes on: see docs/land.md.
// Whatever is too small for `block` is left at its middle height.
[[nodiscard]] std::int32_t get_trial_height(world::Cell center, std::int32_t x, std::int32_t z,
                                            std::int32_t block);

[[nodiscard]] std::int32_t get_height(const world::Land& land, std::int32_t x, std::int32_t z,
                                      std::int32_t block);

struct Layer {
    // In cells, or kDeep for the lowest layer.
    std::int32_t bottom = 0;
    // North-west, north-east, south-west, south-east.
    std::array<std::int32_t, 4> tops{};
    std::int32_t lid = kHigh;
    world::Surface surface = world::Surface::Grass;

    static constexpr std::int32_t kHigh = 1'000'000'000;
};
constexpr std::int32_t kDeep = -1'000'000'000;

// Ground on one square, lowest layer first.
struct Column {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t size = 0;
    std::vector<Layer> layers;
};

// Caves only show in blocks of 4 m or less.
[[nodiscard]] Column make_trial_column(world::Cell center, std::int32_t x, std::int32_t z,
                                       std::int32_t block, bool hollows = true);

// Ignores the walls of a map's land, which cut_square handles.
[[nodiscard]] Column make_column(const world::Land& land, std::int32_t x, std::int32_t z,
                                 std::int32_t block);

// Lines of blocks from west to east, each from the north.
[[nodiscard]] std::vector<Column> make_columns(const world::Land& land, std::int32_t x,
                                               std::int32_t z, std::int32_t across_x,
                                               std::int32_t across_z, std::int32_t block);

// Only a map's land has `grounds`.
struct LandSheet {
    std::vector<Column> columns;
    std::vector<std::int32_t> tops;
    std::vector<MapLand::Ground> grounds;
};
[[nodiscard]] LandSheet make_sheet(const world::Land& land, std::int32_t x, std::int32_t z,
                                   std::int32_t across_x, std::int32_t across_z, std::int32_t block,
                                   bool hollows);

[[nodiscard]] LandSheet make_corner_sheet(const MapLand& map, std::int32_t x, std::int32_t z,
                                          std::int32_t across_x, std::int32_t across_z,
                                          std::int32_t block);

constexpr std::int32_t kMaxLandLevels = 12;
constexpr std::int32_t kLandLevels = 11;
constexpr std::int32_t kLandBlock = 4;

// In blocks.
constexpr std::int32_t kLandTile = 16;
constexpr std::int32_t kLevelStep = 2 * kLandTile;

// The square drawn at one block size.
struct LandLevel {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t block_count = 0;
    std::int32_t block_size = 0;

    friend constexpr bool operator==(const LandLevel&, const LandLevel&) = default;
};
[[nodiscard]] LandLevel get_level_area(const world::Land& land, std::int32_t level,
                                       world::Cell center);

[[nodiscard]] bool is_in_hole(const world::Land& land, std::int32_t x, std::int32_t z,
                              std::int32_t across);

// Empty for a map's land, which is stood on by its faces.
[[nodiscard]] std::vector<world::Piece> make_ground_pieces(const world::Land& land, std::int32_t x,
                                                           std::int32_t z, std::int32_t across_x,
                                                           std::int32_t across_z);

// Triangles in metres from `from`, counter-clockwise from above.
struct LandFaces {
    world::Cell from;
    std::vector<std::array<world::Vec3, 3>> triangles;
};
// The same triangles that are drawn nearby. Empty for the trial land.
[[nodiscard]] LandFaces make_ground_faces(const world::Land& land, std::int32_t x, std::int32_t z,
                                          std::int32_t across_x, std::int32_t across_z);

// With one level it is an island, with its ground among its pieces.
[[nodiscard]] world::Level make_trial_level(world::Cell center, std::int32_t reach,
                                            std::int32_t block, std::int32_t levels);

// The map's land has to outlast the level.
[[nodiscard]] world::Level make_map_level(std::shared_ptr<const MapLand> map, world::Cell start,
                                          std::int32_t reach, std::int32_t block,
                                          std::int32_t levels);

// In steps, as if the land had no holes.
[[nodiscard]] std::int32_t get_ground_height(const world::Land& land, const world::Position& point);

// Goes by the block size drawn there when `center` is the middle.
[[nodiscard]] bool is_in_ground(const world::Land& land, world::Cell center,
                                const world::Position& point);

} // namespace land
