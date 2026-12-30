#pragma once

#include "account/account.h"
#include "bot/walker.h"
#include "dungeon/generator.h"
#include "game/column_store.h"
#include "game/commands.h"
#include "game/place_maker.h"
#include "game/planner.h"
#include "game/seam.h"
#include "land/map_land.h"
#include "physics/runtime.h"
#include "places/places.h"
#include "places/trail.h"
#include "record/value.h"
#include "script/scripts.h"
#include "session/server.h"
#include "sim/sim.h"
#include "store/store.h"
#include "world/level.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// The game's side of a host: the world, its players, and the rules.
// session/server.h runs it. Every machine must step the world the same way, so
// nothing here may draw, read input or read the clock.
namespace game {

// The host saves this often while there are players.
constexpr double kSaveSeconds = 60.0;

// For each client.
constexpr std::size_t kMaxSeats = 8;

// Gives the host new scripts while it runs. The checks have their own.
using ScriptSource = std::function<script::SharedScripts()>;

// Awake columns that touch are in the same group.
struct ColumnGroups {
    std::map<PartId, std::size_t> group_of;
    std::vector<std::vector<PartId>> columns;
};

// The state of the world besides its level.
struct WorldState {
    std::unique_ptr<places::Places> places;
    // As loaded, until the simulation takes them.
    std::optional<sim::ObjectsState> objects;
    double time = 0.0; // world time, in seconds
    timing::TickRate tick_rate;
    std::uint32_t send_rate = session::kDefaultSendRate;
    std::unique_ptr<store::Store> store;
    std::unique_ptr<places::PlaceStorage> stored_places;
    // The places added since the last save.
    std::set<sim::ObjectId> unsaved_places;
    // The hash of each place when the host last made its ground, as far as it has looked.
    std::map<sim::ObjectId, std::uint64_t> made;
    std::set<sim::ObjectId> unsaved_made;
    std::optional<world::Cell> start;
    // Mixed into the passwords of accounts (account/account.h).
    account::Realm realm{};
    account::HostKey host_secret{};
};

// `start` is for new characters when nobody is playing. `block` and `levels`
// are as in land::make_map_level.
struct WorldSetup {
    std::optional<world::Cell> start;
    std::optional<std::filesystem::path> save_folder;
    int block = 4;
    int levels = 11;
};

struct OpenedWorld {
    WorldState state;
    world::Level level;
};

// Opens the saved world, or makes a new one. Returns nothing if it cannot be
// read, or is open already, which also sets `already_open`.
std::optional<OpenedWorld> open_world(std::shared_ptr<const land::MapLand> map,
                                      const WorldSetup& setup, bool* already_open = nullptr);

class Host final : public session::Game {
public:
    // `world` is only given for the world scene. `bot` plays for everyone, in
    // a level of its own. Remote clients build the level from `recipe`.
    Host(world::Level level, std::optional<WorldState> world, script::SharedScripts scripts,
         bool bot, Recipe recipe, ScriptSource script_source);
    ~Host() override;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    Host(Host&&) = delete;
    Host& operator=(Host&&) = delete;

    void set_server(session::Server& server) override;
    [[nodiscard]] Simulation& get_simulation() override {
        return *simulation_;
    }
    // For everyone, from the next tick on. A saved world keeps it.
    void set_tick_rate(timing::TickRate tick_rate);
    // Packets go to each client this often. A saved world keeps it.
    void set_send_rate(std::uint32_t per_second);
    // On a host with a saved world, a seat must log in before it can list or
    // play characters.
    void add_client(session::ClientId client) override;
    void remove_client(session::ClientId client) override;
    // A saved character comes back where it was. A new one appears beside
    // another player, or somewhere new if nobody is playing.
    void handle_message(session::ClientId client, const session::ClientMessage& message) override;
    [[nodiscard]] std::vector<Change> collect_follower_changes(session::ClientId client,
                                                               const std::vector<PartId>& parts,
                                                               bool all) override;
    [[nodiscard]] std::vector<std::vector<PartId>>
    find_parts_in_reach(const std::vector<std::vector<Entity>>& players) const override;
    void add_inputs(Inputs& inputs) override;
    [[nodiscard]] std::optional<account::HostKey> get_host_secret() const override {
        return world_ && world_->store ? std::optional(world_->host_secret) : std::nullopt;
    }
    [[nodiscard]] std::uint32_t get_send_rate() const override {
        return send_rate_;
    }
    void finish_tick() override;

private:
    // A player in the game, and the character they play.
    struct ActivePlayer {
        places::Player player;
        session::ClientId client;
        Seat seat;
        sim::CharacterId character;
        // The character is not in the simulation, and `kept` has it and what
        // it holds.
        bool out_of_world = false;
        sim::CharacterObjects kept;
        std::optional<bot::Walker> walker;
        std::uint64_t ticks = 0;
        // The times it had travelled when its position was last checked, if it was.
        std::optional<std::uint32_t> checked_travels;
        // The column it was over and the version of the places when the places near it
        // were last loaded.
        std::optional<PartId> places_column;
        std::uint64_t places_version = 0;
    };

    // `accounts` holds the account each seat has logged in to.
    struct ClientInfo {
        std::map<Seat, std::string> accounts;
        int failed_logins = 0;
        // Logged once, so that a client cannot fill the log.
        bool sent_invalid_request = false;
    };
    // Kept by account, so that reconnecting does not reset it.
    struct LoginDelay {
        std::uint64_t failures = 0;
        double until = 0.0; // world time, in seconds
    };

    [[nodiscard]] bool has_accounts() const {
        return world_ && world_->store;
    }
    [[nodiscard]] std::optional<account::Account> load_account(std::string_view name) const;
    [[nodiscard]] std::optional<account::Account> get_account(session::ClientId client,
                                                              Seat seat) const;
    [[nodiscard]] bool has_permission(session::ClientId client, Seat seat,
                                      std::string_view flag) const;
    void save_account(const account::Account& account);
    // Makes others wait after repeated wrong proofs, but not the host's own player.
    void limit_logins(const std::string& name);
    using CommandResult = std::expected<record::Value, std::string>;
    // One for each type of message, or handle_message does not compile.
    void handle(session::ClientId client, const ListCharacters& list);
    void handle(session::ClientId client, const Join& request);
    void handle(session::ClientId client, const Leave& leave);
    void handle(session::ClientId client, const SetMode& set);
    void handle(session::ClientId client, const MoveCharacter& move);
    void handle(session::ClientId client, const AskCharacter& ask);
    void handle(session::ClientId client, const Login& login);
    void handle(session::ClientId client, const Command& message);
    // The server keeps these to itself.
    static void handle(session::ClientId /*client*/, const session::Input& /*input*/) {}
    static void handle(session::ClientId /*client*/, const session::Follow& /*follow*/) {}
    static void handle(session::ClientId /*client*/, const session::FollowProgress& /*progress*/) {}
    [[nodiscard]] static CommandResult run_command(const ListCommands& list);
    [[nodiscard]] CommandResult run_command(const SetTickRate& set);
    [[nodiscard]] CommandResult run_command(const SetSendRate& set);
    [[nodiscard]] CommandResult run_command(const ReloadScripts& reload);
    [[nodiscard]] CommandResult run_command(const SetFlag& set);
    [[nodiscard]] CommandResult run_command(const RemoveFlag& remove);
    void send_command_answer(session::ClientId client, Seat seat, std::uint32_t number,
                             const CommandResult& result);
    // A command that is answered once the password is hashed on another thread.
    struct PasswordChange {
        session::ClientId client;
        Seat seat;
        std::uint32_t number = 0;
        std::string name;
        bool is_new = false;
        bool by_admin = false;
        work::Task<std::optional<account::ProofHash>> hash;
    };
    [[nodiscard]] std::optional<std::string>
    check_password_change(const PasswordChange& change) const;
    [[nodiscard]] std::optional<std::string> start_password_change(PasswordChange change,
                                                                   const std::string& password);
    void finish_password_changes();
    [[nodiscard]] CommandResult update_flag(const std::string& name, const std::string& flag,
                                            bool on);
    [[nodiscard]] sim::CharacterId get_new_number() const;
    // Returns the reason a player may not join, which may be empty, or nothing
    // if they may. Sets `name` for a new character.
    [[nodiscard]] std::optional<std::string>
    check_join(session::ClientId client, const Join& request, std::string& name) const;

    [[nodiscard]] ActivePlayer* find_player_in_seat(session::ClientId client, Seat seat);
    [[nodiscard]] ActivePlayer* find_player_by_number(sim::CharacterId number) const;
    [[nodiscard]] bool is_name_taken(std::string_view name) const;
    [[nodiscard]] std::vector<CharacterInfo>
    gather_characters(const account::Account& account) const;
    // Tells followers about a change. `touched` is every column it involves,
    // or nothing if all followers need it.
    void report_change(Change change, std::optional<std::vector<PartId>> touched);
    [[nodiscard]] PartId get_character_column(sim::CharacterId character) const;
    void add_character(sim::CharacterObjects added);
    [[nodiscard]] sim::CharacterObjects remove_character(sim::CharacterId id);
    void set_modes(sim::CharacterId id, std::uint8_t modes);
    void send_to_partition(PartitionMessage message);
    void send_all_to_partitions(std::vector<PartitionMessage> messages);
    void choose_start(ActivePlayer& active);
    [[nodiscard]] world::Position find_position_beside(const ActivePlayer& active) const;
    void remove_player(session::ClientId client, Seat seat);
    void take_out_of_world(ActivePlayer& active);
    // Works for characters outside the simulation too.
    [[nodiscard]] world::Position get_feet(const ActivePlayer& active) const;
    [[nodiscard]] bool is_clear_of_others(const ActivePlayer& active,
                                          const world::Position& at) const;
    // Moves the character as if it were new, with what it holds.
    void move_player(ActivePlayer& active, const world::Position& feet);
    // The paths of players are long, so most saves leave them out.
    enum class Trails : std::uint8_t { Nobody, Everyone };
    // Does not wait for the disk. Always has the trail of a player who is `leaving`.
    void save(Trails trails, const ActivePlayer* leaving = nullptr);
    [[nodiscard]] const std::map<sim::ObjectId, places::KnownPlace>& get_places() const;
    struct ClientPlaces;
    [[nodiscard]] bool make_place(sim::ObjectId id, const places::Placement& placement);
    // Puts right what no longer fits a place whose ground is not what it last was.
    void check_made_place(const places::Place& place);
    [[nodiscard]] std::optional<std::uint64_t> find_made_hash(sim::ObjectId id);
    void move_lost_players();
    [[nodiscard]] script::Version get_scripts_version() const;
    [[nodiscard]] std::int32_t get_seen_distance(const places::Placement& placement);
    // Adds the object that brings the place at once, and its ground a second later.
    sim::ObjectId add_place(const places::Placement& placement, const dungeon::Outside& outside);
    [[nodiscard]] bool is_placed(const places::KnownPlace& place) const;
    // True if the scripts in use cannot make it.
    [[nodiscard]] bool has_failed(const places::KnownPlace& place) const;
    void finish_coming_places();
    void finish_place(sim::ObjectId id);
    void load_places_near(const world::Position& at);
    void load_places_near_players();
    // Creates what the world places in the columns near players, if they are new or
    // were forgotten.
    void fill_bare_columns();
    [[nodiscard]] bool fill_column(world::Sector column);
    // A place's ground and new scripts are used this long after they are asked for.
    static constexpr double kSecondsOfNotice = 1.0;
    // Loaded and sent to all clients, but not used before the world time `due`.
    struct ComingScripts {
        script::SharedScripts scripts;
        script::SharedScripts client_scripts;
        sim::SharedKinds kinds;
        std::unique_ptr<Planner> planner;
        double due = 0.0; // world time, in seconds
    };
    [[nodiscard]] static script::SharedScripts choose_client_scripts(script::Scripts scripts);
    [[nodiscard]] ClockSet make_clock_change() const;
    void check_coming_scripts();
    // Returns their version.
    script::Version prepare_scripts(script::Scripts scripts);
    void send_coming_scripts(session::ClientId client);
    void replace_scripts(ComingScripts coming);
    // Sends each client the places that its players can see.
    void send_places();
    void send_places_to(session::ClientId client, ClientPlaces& told);
    void update_ground(const std::vector<world::Area>& changed);
    void handle_rule_messages();
    [[nodiscard]] ActivePlayer* find_named_player(const sim::Message& message,
                                                  std::string_view name);
    void update_trail(ActivePlayer& active);

    // The land has a hole at each place.
    world::Level level_;
    Recipe recipe_;
    script::SharedScripts scripts_;
    script::SharedScripts client_scripts_;
    ScriptSource script_source_;
    std::shared_ptr<SharedPlaces> shared_places_;
    // Of the scripts in use.
    dungeon::SharedGenerator dungeons_;
    std::optional<WorldState> world_;
    session::Server* server_ = nullptr;
    std::map<session::ClientId, ClientInfo> clients_;
    bool bot_;
    // The distance from which the places of each kind and plan are seen, in cells.
    std::map<std::pair<std::string, std::string>, std::int32_t> seen_distances_;
    // The places found changed since the last tick.
    std::vector<sim::ObjectId> changed_places_;
    // Places whose ground comes later, with the world time when it does, in seconds.
    std::map<sim::ObjectId, double> coming_places_;
    PlaceMaker place_maker_;
    // Raised whenever there are more places, or one is made.
    std::uint64_t places_version_ = 0;
    // The ground that each of the latest versions changed, or nothing for a change
    // that may be anywhere. So a new place far away costs the other players nothing.
    struct PlacesChange {
        std::uint64_t version = 0;
        std::optional<world::Area> area;
    };
    std::deque<PlacesChange> places_changes_;
    void raise_places_version(std::optional<world::Area> area);
    // Returns true if the places may have changed between two cells since a version.
    [[nodiscard]] bool has_place_changed(std::uint64_t version, world::Cell low,
                                         world::Cell high) const;
    struct FollowerPlaces {
        std::set<sim::ObjectId> wanted;
        std::map<sim::ObjectId, places::Placement> coming;
    };
    [[nodiscard]] FollowerPlaces find_follower_places(const std::vector<PartId>& parts) const;
    // The places that a client simulates and draws, and those it was told may come.
    struct ClientPlaces {
        std::set<sim::ObjectId> followed;
        std::set<sim::ObjectId> announced;
        std::vector<PartId> followed_parts;
        std::uint64_t followed_version = 0;
        std::map<sim::ObjectId, bool> shown; // true if whole
        std::vector<world::Cell> positions;
        std::uint64_t shown_version = 0;
    };
    std::map<session::ClientId, ClientPlaces> client_places_;
    // The groups of the awake columns, as they were when last asked for.
    mutable std::vector<PartId> grouped_columns_;
    mutable ColumnGroups column_groups_;
    std::uint64_t ticks_since_save_ = 0;
    std::uint32_t send_rate_ = session::kDefaultSendRate;
    physics::Runtime runtime_;
    std::map<std::string, LoginDelay, std::less<>> login_delays_;
    std::vector<PasswordChange> password_changes_;
    std::unique_ptr<ColumnStore> columns_;
    std::unique_ptr<sim::Simulation> simulation_;
    // In the order they joined.
    std::vector<std::unique_ptr<ActivePlayer>> players_;
    // Those who are saved or were here before, and are not playing.
    std::map<sim::CharacterId, places::Player> absent_players_;
    std::uint64_t highest_saved_number_ = 0;
    // Declared last so that it is destroyed first: its background work reads
    // the land.
    class PlannerWorld;
    std::unique_ptr<Planner::WorldAccess> planner_world_;
    std::unique_ptr<Planner> planner_;
    std::optional<ComingScripts> coming_scripts_;
};

[[nodiscard]] std::unique_ptr<session::Game>
create_host(world::Level level, std::optional<WorldState> world, script::SharedScripts scripts,
            bool bot, Recipe recipe = {}, ScriptSource script_source = script::read_scripts);

} // namespace game
