#pragma once

#include "chance/chance.h"
#include "dungeon/generator.h"
#include "places/places.h"
#include "places/spots.h"
#include "places/trail.h"
#include "script/scripts.h"
#include "sim/ids.h"
#include "sim/object.h"
#include "work/work.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct lua_State;
namespace script {
class Machine;
} // namespace script

// Runs the host's script `planner`, which places things near players. Turns
// run one at a time, but slow searches run in the background.
namespace game {

class Planner {
public:
    // The name of its script.
    static constexpr std::string_view kScript = "planner";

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
        [[nodiscard]] virtual places::Places& get_places() = 0;
        [[nodiscard]] virtual std::vector<sim::CharacterId> get_players() const = 0;
        // Returns nothing if the player has left.
        [[nodiscard]] virtual std::optional<world::Position>
        find_position(sim::CharacterId player) const = 0;
        // See sim::Objects::read_value.
        [[nodiscard]] virtual sim::Value read_object(sim::ObjectId object,
                                                     std::string_view name) const = 0;
        // The nearest free position to a player that one can walk to from there.
        [[nodiscard]] virtual world::Position find_free_beside(sim::CharacterId player) const = 0;
        // Set if the program was told where new players start.
        [[nodiscard]] virtual std::optional<world::Position> get_given_start() const = 0;
        // The places players have seen near a point. `reach` is in cells.
        [[nodiscard]] virtual places::Viewpoints find_remembered(world::Cell near,
                                                                 std::int32_t reach) const = 0;
        [[nodiscard]] virtual double get_world_time() const = 0; // in seconds
        // Adds the object that brings the place. `outside` has values for it.
        virtual sim::ObjectId add_place(const places::Placement& placement,
                                        const dungeon::Outside& outside) = 0;
    };

    Planner(WorldAccess& access, script::SharedScripts scripts, dungeon::SharedGenerator dungeons);
    ~Planner();
    Planner(const Planner&) = delete;
    Planner& operator=(const Planner&) = delete;
    Planner(Planner&&) = delete;
    Planner& operator=(Planner&&) = delete;

    [[nodiscard]] static std::string get_script_types();

    // Continues the current turn if it is ready, or starts the next one.
    void run_tick();

    // Asks the script where a new player starts, and waits for it. `seed` is for its random
    // numbers.
    [[nodiscard]] world::Position find_start(std::uint64_t seed);

    void remove_player(sim::CharacterId player);

private:
    // `outside` is set once it has been worked out.
    struct SpotState {
        places::Spot spot;
        std::optional<dungeon::Outside> outside;
    };
    using Spots = work::Task<std::vector<places::Spot>>;
    using Way = work::Task<std::optional<dungeon::Outside>>;
    // A turn in progress. `pending` is what it waits for, and `way_target` the
    // spot that a pending way leads to.
    struct Turn {
        sim::CharacterId player;
        lua_State* thread = nullptr;
        int ref = 0;
        std::variant<std::monostate, Spots, Way> pending;
        std::shared_ptr<SpotState> way_target;
        // The result for find_start, which has no player.
        world::Position start;
    };
    struct ScriptApi;

    void load_script();
    // Runs a function of the script with the player, if there is one, and the world.
    void start_turn(int function_ref, std::optional<sim::CharacterId> player);
    // Waits for whatever the current turn is waiting for.
    void finish_turn();
    [[nodiscard]] bool is_ready() const;
    void continue_turn();
    void resume(int values);
    void end_turn(double wait);
    std::optional<sim::ObjectId> fill_spot(SpotState& held);
    [[nodiscard]] world::Position get_middle(const places::KnownPlace& place) const;

    WorldAccess& access_;
    dungeon::SharedGenerator dungeons_;
    std::unique_ptr<script::Machine> machine_;
    int step_ref_ = 0;
    int start_ref_ = 0;
    int world_ref_ = 0;
    // The world time when each player's next turn is due, in seconds.
    std::map<sim::CharacterId, double> next_turns_;
    std::unique_ptr<Turn> turn_;
    chance::Stream chance_{0};
    // Destroying unfinished work would block, so it is kept until done.
    std::vector<std::variant<std::monostate, Spots, Way>> abandoned_;
};

} // namespace game
