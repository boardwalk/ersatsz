#pragma once

#include "bot/walker.h"
#include "physics/runtime.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/journey.h"
#include "world/land.h"
#include "world/map_land.h"
#include "world/places.h"
#include "world/position.h"
#include "world/site.h"
#include "world/trail.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The game as it goes on: what happens, a tick at a time, given what the
// player asks of it each tick. Every machine that plays the same world has
// to step it the same, so nothing here draws, hears a device or reads the
// clock. What is only seen, the camera and anything else that moves on
// screen without changing what happens, goes on in the client, as often as
// it draws, reading this.
namespace game {

// How far the finest blocks of a land are drawn from what the camera looks
// at, in cells: 384 m. Each size after reaches twice as far.
constexpr std::int32_t kLandReach = 768;

// The ground of a land for whichever chunk is asked for: blocks of the
// made-up land, and of the land of a map the surface that is drawn of it.
// The land is read as it is when the ground is made, holes and all, and
// must outlive the ground.
sim::Ground land_ground_of(const world::Land& land);

// What the world has beside its level: what has been placed in it, the
// player, their way through it, and the folder they are kept in, if they are
// kept. Each is where it is for as long as the game is.
struct WorldState {
    std::unique_ptr<world::Places> places;
    std::unique_ptr<world::Player> player;
    std::unique_ptr<world::Journey> journey;
    std::filesystem::path keep;
};

// How the world is opened: which player plays; where they come into the
// world if they are new and that is asked for; the folder the world and the
// players are kept in, if they are kept; and the land's blocks, as
// world::mapped_land takes them.
struct WorldSetup {
    std::uint64_t player = 1;
    std::optional<world::Cell> start;
    std::optional<std::filesystem::path> keep;
    int block = 4;
    int levels = 11;
};

// The world as it is kept, with a player in it, and the level they are in.
struct Opened {
    WorldState state;
    world::Dungeon level;
};

// Reads what has been placed in the world and the player from where they
// are kept, or begins them anew: a new player comes in at the start asked
// for, or if none was, the first at a place chosen on the world that is kept
// in assets and every other somewhere chosen by chance. Then places the
// player's way ahead of them. Nothing, and says why, if what is kept cannot
// be read, or there is no land there.
std::optional<Opened> open_world(const world::MapLand& map, const WorldSetup& setup);

// What happened in a tick that is seen.
struct Stepped {
    // Whether the character went through a portal, and where its feet were
    // before it did.
    bool crossed = false;
    world::Position before;
};

class Game {
public:
    // A game in `level`; in the world scene with `world` round it, its land
    // made from `map`, which the game keeps for as long as it is. With
    // `bot`, a bot plays and what the player asks is not heard. What was
    // placed as the world was opened is kept at once.
    Game(world::Dungeon level, std::optional<WorldState> world,
         std::shared_ptr<const world::MapLand> map, bool bot);
    ~Game() = default;
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;
    Game(Game&&) = delete;
    Game& operator=(Game&&) = delete;

    // One tick, with what the player asks of the character. In the world
    // scene, a second at a time, where the character is goes on the
    // player's trail; when it goes into the dungeon it was to go into, or
    // comes out of the way out of one, the next site is looked for, aside
    // while the game goes on, and the world is kept; and once one has been
    // found, it is placed.
    Stepped step(const sim::Input& input);

    // Puts the character down at `feet` in a new partition: in the world
    // scene, holding the keys it held, with the doors it opened open. The
    // partition it was in goes first: there is one at a time.
    void start_again(const world::Position& feet);

    // In the world scene, keeps what has been placed and the player, with
    // their feet at `feet`, if they are kept.
    void keep(const world::Position& feet);

    // The level as the game has it: with a hole in its land over each site
    // that has been placed.
    [[nodiscard]] const world::Dungeon& level() const {
        return level_;
    }
    [[nodiscard]] const sim::Partition& partition() const {
        return *partition_;
    }
    [[nodiscard]] bool bot_plays() const {
        return walker_.has_value();
    }
    // The sites that have been placed in the world, oldest first: none
    // outside the world scene.
    [[nodiscard]] const std::deque<world::PlacedSite>& sites() const;
    // Every portal, and every lock: the level's own, and those of the sites.
    [[nodiscard]] std::vector<const world::Portal*> portals() const;
    [[nodiscard]] std::vector<const world::Lock*> locks() const;
    // Where going back takes the character.
    [[nodiscard]] world::Position start() const;
    // How the game is going, a few words to a line.
    [[nodiscard]] std::vector<std::string> status() const;

private:
    [[nodiscard]] std::unique_ptr<sim::Partition> new_partition(const world::Position& feet) const;
    void hole_new_sites();
    void came_through_portal();
    void follow_player();
    void look_for_next();
    void place_what_was_found();

    // The land of the map that the level's land is made from, if it is made
    // from one. It comes before everything that uses it, so that it is the
    // last of them to go.
    std::shared_ptr<const world::MapLand> map_;
    world::Dungeon level_;
    std::optional<WorldState> world_;
    // How many of the sites placed have a hole in the level's land.
    std::size_t holed_ = 0;
    // The next site of the player's way, while it is being looked for.
    std::future<std::optional<world::SiteAndWay>> searching_;
    physics::Runtime runtime_;
    // The world the character is in. It is made again, somewhere else, when
    // the character starts again.
    std::unique_ptr<sim::Partition> partition_;
    std::optional<bot::Walker> walker_;
    // How many times the character had gone through a portal at the last
    // tick, and how many ticks it has been followed for.
    std::uint32_t portals_ = 0;
    std::uint64_t ticks_ = 0;
};

} // namespace game
