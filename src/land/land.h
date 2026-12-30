#pragma once

#include "land/map_land.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <array>
#include <cstdint>
#include <vector>

namespace land {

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

// Triangles in metres from `from`, counter-clockwise from above.
struct LandFaces {
    world::Cell from;
    std::vector<std::array<world::Vec3, 3>> triangles;
};
// The same triangles that are drawn nearby.
[[nodiscard]] LandFaces make_ground_faces(const world::Land& land, std::int32_t x, std::int32_t z,
                                          std::int32_t across_x, std::int32_t across_z);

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
