#pragma once

#include "places/places.h"
#include "places/site.h"
#include "places/spots.h"
#include "places/trail.h"
#include "work/work.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

struct lua_State;

// The planner: what puts things on the land ahead of the players. What is
// put where, and when, is for a script to say (assets/planner.luau; what it
// is given is in its types, assets/types/planner.luau); this runs it, and
// does what it asks.
//
// Only a host has one. What it does is told to those that follow as
// anything done to the world is, so nothing it goes by has to be the same
// anywhere else, and it need not come out the same twice.
//
// A player's turn may take longer than a tick: looking for spots, and for a
// way to one, is done aside, and the turn goes on once it is done. There is
// one turn at a time, for all the players, since each is to see what the
// one before it placed.
namespace game {

class Planner {
public:
    // What a planner is given of a player who is in.
    struct Player {
        const places::Player* kept = nullptr;
        world::Position at;
        bool flying = false;
    };

    // The world as whoever has a planner gives it, which outlives it.
    class Given {
    public:
        Given() = default;
        virtual ~Given() = default;
        Given(const Given&) = delete;
        Given& operator=(const Given&) = delete;
        Given(Given&&) = delete;
        Given& operator=(Given&&) = delete;

        [[nodiscard]] virtual const world::Land& land() const = 0;
        [[nodiscard]] virtual places::Places& places() = 0;
        // Who is in, by number, in any order; and one of them, if they are.
        [[nodiscard]] virtual std::vector<std::uint64_t> players() const = 0;
        [[nodiscard]] virtual std::optional<Player> player(std::uint64_t number) const = 0;
        // Where players have been and are, within `reach` cells of one.
        [[nodiscard]] virtual places::Remembered remembered(world::Cell near,
                                                            std::int32_t reach) const = 0;
        // Something has been put among the places, under this number.
        virtual void placed(std::uint32_t number) = 0;
    };

    // With the script in `file`. If it cannot be run, that is said, and
    // nothing is ever placed.
    Planner(Given& given, const std::filesystem::path& file);
    ~Planner();
    Planner(const Planner&) = delete;
    Planner& operator=(const Planner&) = delete;
    Planner(Planner&&) = delete;
    Planner& operator=(Planner&&) = delete;

    // The types of all that the script is given, as Luau writes them:
    // assets/types/planner.luau, which `ersatsz-luaucheck --write` writes.
    [[nodiscard]] static std::string types();

    // After each tick: the turn being taken goes on, if what it waits for
    // is done; or the player who has waited longest for theirs has one.
    void ticked();

    // Gives a player turns until one places nothing, waiting for each: for
    // one who is about to come in, to find things already there. How many
    // were placed.
    int settle(std::uint64_t player);

    // A player has left: their turn, if they are having it, comes to
    // nothing.
    void left(std::uint64_t player);

private:
    // A spot as the script has it, with the site that fits there once that
    // has been worked out.
    struct Held {
        places::Spot spot;
        std::optional<places::Site> site;
    };
    using Spots = work::Aside<std::vector<places::Spot>>;
    using Way = work::Aside<std::optional<places::Site>>;
    // A turn being taken: whose, the thread of the script it is taken in,
    // what it waits for, and for a way, to which spot.
    struct Taking {
        std::uint64_t player = 0;
        lua_State* thread = nullptr;
        int ref = 0;
        std::variant<std::monostate, Spots, Way> waits;
        std::shared_ptr<Held> to;
        int placed = 0;
    };
    // What the script calls.
    struct Calls;

    void open(const std::filesystem::path& file);
    void begin(std::uint64_t player);
    [[nodiscard]] bool ready() const;
    void go_on();
    void resume(int given);
    void end(double wait);
    void report(const std::string& what);
    std::optional<std::uint32_t> put(Held& held);

    Given& given_;
    lua_State* state_;
    int step_ = 0;
    int world_ = 0;
    std::uint64_t ticks_ = 0;
    // The tick each player's next turn is due: at once, for one who has
    // had none.
    std::map<std::uint64_t, std::uint64_t> due_;
    std::unique_ptr<Taking> taking_;
    // What was being worked out for players who have left. It is let go of
    // once it is done, since letting go of what is being done waits for it.
    std::vector<std::variant<std::monostate, Spots, Way>> abandoned_;
    // What has been said of the script failing, each once.
    std::map<std::string, int> reported_;
};

} // namespace game
