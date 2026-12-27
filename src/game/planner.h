#pragma once

#include "dungeon/generator.h"
#include "places/places.h"
#include "places/site.h"
#include "places/spots.h"
#include "places/trail.h"
#include "script/scripts.h"
#include "timing/tick_rate.h"
#include "work/work.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

struct lua_State;

// Runs the host's script `planner`, which places things near players. Turns
// run one at a time, but slow searches run in the background.
namespace game {

class Planner {
public:
    struct Player {
        const places::Player* saved = nullptr;
        world::Position at;
        bool flying = false;
    };

    // The planner's access to the world. Must outlive the planner.
    class WorldAccess {
    public:
        WorldAccess() = default;
        virtual ~WorldAccess() = default;
        WorldAccess(const WorldAccess&) = delete;
        WorldAccess& operator=(const WorldAccess&) = delete;
        WorldAccess(WorldAccess&&) = delete;
        WorldAccess& operator=(WorldAccess&&) = delete;

        [[nodiscard]] virtual const world::Land& get_land() const = 0;
        [[nodiscard]] virtual places::PlacedSites& get_placed_sites() = 0;
        [[nodiscard]] virtual std::vector<std::uint64_t> get_players() const = 0;
        [[nodiscard]] virtual std::optional<Player> find_player(std::uint64_t number) const = 0;
        // The places players have seen near a point. `reach` is in cells.
        [[nodiscard]] virtual places::Viewpoints find_remembered(world::Cell near,
                                                                 std::int32_t reach) const = 0;
        // Returns the number of the new site.
        virtual std::uint32_t add_site(const places::Placement& placement) = 0;
    };

    // If the script cannot run, this logs an error and never places anything.
    Planner(WorldAccess& access, const script::SharedScripts& scripts,
            dungeon::SharedGenerator dungeons, timing::TickRate tick_rate = {});
    ~Planner();
    Planner(const Planner&) = delete;
    Planner& operator=(const Planner&) = delete;
    Planner(Planner&&) = delete;
    Planner& operator=(Planner&&) = delete;

    [[nodiscard]] static std::string get_script_types();

    // Continues the current turn if it is ready, or starts the next one.
    void run_tick();

    // Blocks until a turn places nothing. Returns how many were placed.
    int run_turns_for(std::uint64_t player);

    void remove_player(std::uint64_t player);

private:
    // `site` is set once it has been worked out.
    struct SpotState {
        places::Spot spot;
        std::optional<places::Site> site;
    };
    using Spots = work::Task<std::vector<places::Spot>>;
    using Way = work::Task<std::optional<places::Site>>;
    // A turn in progress. `pending` is what it waits for, and `way_target` the
    // spot that a pending way leads to.
    struct Turn {
        std::uint64_t player = 0;
        lua_State* thread = nullptr;
        int ref = 0;
        std::variant<std::monostate, Spots, Way> pending;
        std::shared_ptr<SpotState> way_target;
        int placed_count = 0;
    };
    struct ScriptApi;

    void load_script(const script::SharedScripts& scripts);
    void start_turn(std::uint64_t player);
    [[nodiscard]] bool is_ready() const;
    void continue_turn();
    void resume(int values);
    void end_turn(double wait);
    void report_once(const std::string& what);
    std::optional<std::uint32_t> fill_spot(SpotState& held);

    WorldAccess& access_;
    dungeon::SharedGenerator dungeons_;
    lua_State* state_;
    int step_ref_ = 0;
    int world_ref_ = 0;
    timing::TickRate tick_rate_;
    std::uint64_t ticks_ = 0;
    // The tick when each player's next turn is due.
    std::map<std::uint64_t, std::uint64_t> next_turns_;
    std::unique_ptr<Turn> turn_;
    // Destroying unfinished work would block, so it is kept until done.
    std::vector<std::variant<std::monostate, Spots, Way>> abandoned_;
    // Counts each error, to log it only once.
    std::map<std::string, int> reported_;
};

} // namespace game
