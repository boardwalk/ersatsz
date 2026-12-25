#pragma once

#include "world/pieces.h"
#include "world/position.h"
#include "world/spaces.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace land {
class MapLand;
} // namespace land

namespace world {

struct Land {
    // If the land has a map, this is only where the level starts.
    Cell center;
    // Not owned. Null for generated land.
    const land::MapLand* map = nullptr;
    // The level's own ground goes this many cells from the center, in blocks
    // of `block_size` cells.
    std::int32_t reach = 0;
    std::int32_t block_size = 0;
    std::int32_t levels = 0; // the number of block sizes that it is drawn in
    // The first pieces of the level are its ground, down to `bottom`.
    std::size_t ground_piece_count = 0;
    std::int32_t bottom = 0;
    // The surface is left out inside these, so that ways underground can be
    // cut. Only their extent east and south counts.
    std::vector<Box> holes;
};

// A one-way doorway to somewhere else. Both positions are the middle of the
// doorway's foot.
struct Portal {
    Position position;
    // In quarter turns from east towards south, like `quarter_turns`.
    std::uint8_t facing = 0;
    Position to;
    std::uint8_t quarter_turns = 0;

    bool operator==(const Portal&) const = default;
};

constexpr float kPortalWidth = 2.0F;
constexpr float kPortalHeight = 3.0F;

[[nodiscard]] constexpr Vec3 rotate_quarters(Vec3 v, std::uint8_t quarters) {
    switch (quarters % 4U) {
    case 1:
        return {-v.z, v.y, v.x};
    case 2:
        return {-v.x, v.y, -v.z};
    case 3:
        return {v.z, v.y, -v.x};
    default:
        return v;
    }
}

[[nodiscard]] Position get_exit_position(const Portal& portal, const Position& position);

// The reverse of get_exit_position().
[[nodiscard]] Position get_entry_position(const Portal& portal, const Position& position);

// Returns the share of the way at which it goes through the portal, if it does.
[[nodiscard]] std::optional<float> find_portal_crossing(const Portal& portal, const Position& from,
                                                        const Position& to);

[[nodiscard]] bool is_portal_crossed(const Portal& portal, const Position& from,
                                     const Position& to);

// An object that is in the level at the start. The script of its kind
// (assets/kinds) gives its values their meaning.
struct LevelObject {
    std::string kind;
    Position position;
    std::vector<std::pair<std::string, std::variant<bool, double, std::string, Vec3, Position>>>
        values;
};

[[nodiscard]] LevelObject make_portal_object(const Portal& portal);

struct Level {
    std::vector<Piece> pieces;
    // Roofed spaces first, then the ones open to the sky.
    std::vector<Space> spaces;
    std::size_t open_space_count = 0;
    Space sky; // all the air above the ground
    std::optional<Land> land;
    std::vector<LevelObject> objects;
    Position start;
    // A walk from the start to the gold, and back by another way. Tests use it
    // to check that the way is open.
    std::vector<Position> circuit;
    std::size_t positions_to_gold = 0;
};

[[nodiscard]] constexpr bool is_open_to_sky(const Level& level, std::size_t space) {
    return space + level.open_space_count >= level.spaces.size();
}

} // namespace world
