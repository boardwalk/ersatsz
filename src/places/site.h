#pragma once

#include "dungeon/generator.h"
#include "places/rooms.h"
#include "script/scripts.h"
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
    std::string kind; // of dungeon, which the scripts may not know
    world::Box envelope;
    dungeon::Cutting cutting;
    // From the bottom up.
    std::vector<world::Box> tower;

    bool operator==(const Site&) const = default;
};

// For a site that was loaded or received.
[[nodiscard]] bool is_valid(const Site& site);

// Everything above the ground that blocks the way, as seen from above.
[[nodiscard]] std::vector<world::Box> get_site_obstacles(const Site& site);

// The lowest corner of a free square, 2 m wide, beside the west end of the cutting.
[[nodiscard]] world::Cell get_free_corner(const Site& site);

// As seen from above.
[[nodiscard]] world::Box get_site_area(const Site& site);

// In cells above the highest ground under it.
constexpr std::int32_t kTowerHeight = 84;

// Enough for a cutting on ground that rises a little.
[[nodiscard]] world::Cell get_site_room_size(const script::SharedScripts& scripts,
                                             std::string_view kind);

[[nodiscard]] std::optional<Site> make_site(const script::SharedScripts& scripts,
                                            const world::Land& land, const Room& room,
                                            std::string_view kind);

// Finds a walk to the top of the cutting, if there is one without a long detour.
[[nodiscard]] std::optional<std::vector<world::Position>>
find_way_to_site(const world::Land& land, world::Cell from, const Site& site,
                 const std::vector<world::Box>& obstacles);

[[nodiscard]] dungeon::GeneratedDungeon make_site_dungeon(const script::SharedScripts& scripts,
                                                          const Site& site, std::uint64_t seed,
                                                          std::uint32_t first_attempt = 0);

// Only what can be seen from outside: the cutting and the tower.
[[nodiscard]] world::Level make_site_exterior(const Site& site);

// Keeps the roofed spaces of both before those open to the sky.
void add_spaces(world::Level& level, const world::Level& dungeon);

[[nodiscard]] std::uint64_t make_site_seed(const Site& site);

} // namespace places
