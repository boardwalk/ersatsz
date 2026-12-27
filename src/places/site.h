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

struct Site {
    world::Box envelope;
    dungeon::Cutting cutting;
    // From the bottom up.
    std::vector<world::Box> tower;

    bool operator==(const Site&) const = default;
};

// Everything above the ground that blocks the way, as seen from above.
[[nodiscard]] std::vector<world::Box> get_site_obstacles(const Site& site);

// The lowest corner of a free square, 2 m wide, beside the west end of the cutting.
[[nodiscard]] world::Cell get_free_corner(const Site& site);

// In cells above the highest ground under it.
constexpr std::int32_t kTowerHeight = 84;

// The size of the area that a site claims, with enough for a cutting on ground that rises
// a little.
[[nodiscard]] world::Cell get_site_room_size(const dungeon::Kind& kind);

// Fits a site into the area that it claims, always the same way. Holes in the land do not
// matter. Returns nothing if the ground is unsuitable.
[[nodiscard]] std::optional<Site> make_site(world::Land land, const world::Box& area,
                                            const dungeon::Kind& kind);

// Finds a walk to the top of the cutting, if there is one without a long detour.
[[nodiscard]] std::optional<std::vector<world::Position>>
find_way_to_site(const world::Land& land, world::Cell from, const Site& site,
                 const std::vector<world::Box>& obstacles);

[[nodiscard]] dungeon::GeneratedDungeon make_site_dungeon(const dungeon::Generator& dungeons,
                                                          std::string_view plan, const Site& site,
                                                          std::uint64_t seed);

// Only what can be seen from outside: the cutting and the tower.
[[nodiscard]] world::Level make_site_exterior(const Site& site);

// Keeps the roofed spaces of both before those open to the sky.
void add_spaces(world::Level& level, const world::Level& dungeon);

// Small enough to be a number in a script.
[[nodiscard]] std::uint64_t make_site_seed(const world::Box& area);

} // namespace places
