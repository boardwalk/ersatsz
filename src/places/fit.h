#pragma once

#include "dungeon/generator.h"
#include "places/rooms.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A dungeon under the land of a map, with a cutting that leads down to it and
// a tower. docs/world.md says more.
namespace places {

struct Fit {
    world::Box envelope;
    dungeon::Cutting cutting;
    // From the bottom up.
    std::vector<world::Box> tower;

    bool operator==(const Fit&) const = default;
};

// Everything above the ground that blocks the way, as seen from above.
[[nodiscard]] std::vector<world::Box> get_place_obstacles(const Fit& fit);

// The lowest corner of a free square, 2 m wide, beside the west end of the cutting.
[[nodiscard]] world::Cell get_free_corner(const Fit& fit);

// In cells above the highest ground under it.
constexpr std::int32_t kTowerHeight = 84;

// The size of the area that a place claims, with enough for a cutting on ground that rises
// a little.
[[nodiscard]] world::Cell get_place_room_size(const dungeon::Kind& kind);

// Fits a place into the area that it claims, always the same way. Holes in the land do not
// matter. Returns nothing if the ground is unsuitable.
[[nodiscard]] std::optional<Fit> make_fit(world::Land land, const world::Box& area,
                                          const dungeon::Kind& kind);

// Finds a walk to the top of the cutting, if there is one without a long detour.
[[nodiscard]] std::optional<std::vector<world::Position>>
find_way_to_place(const world::Land& land, world::Cell from, const Fit& fit,
                  const std::vector<world::Box>& obstacles);

[[nodiscard]] dungeon::GeneratedDungeon make_place_dungeon(const dungeon::Generator& dungeons,
                                                           std::string_view plan, const Fit& fit,
                                                           std::uint64_t seed);

// Only what can be seen from outside: the cutting and the tower.
[[nodiscard]] world::Level make_place_exterior(const Fit& fit);

// Keeps the roofed spaces of both before those open to the sky.
void add_spaces(world::Level& level, const world::Level& dungeon);

// Small enough to be a number in a script.
[[nodiscard]] std::uint64_t make_place_seed(const world::Box& area);

} // namespace places
