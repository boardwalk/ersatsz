#pragma once

#include "account/account.h"
#include "bot/walker.h"
#include "files/files.h"
#include "game/column_store.h"
#include "game/object_messages.h"
#include "game/planner.h"
#include "game/seam.h"
#include "game/site_maker.h"
#include "land/land.h"
#include "land/map_land.h"
#include "physics/runtime.h"
#include "places/places.h"
#include "places/site.h"
#include "places/trail.h"
#include "session/server.h"
#include "sim/sim.h"
#include "store/store.h"
#include "world/level.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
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

// The host saves at least this often while there are players.
constexpr std::uint64_t kSaveTicks = std::uint64_t{60} * sim::kTicksPerSecond;

// The state of the world besides its level.
struct WorldState {
    std::unique_ptr<places::PlacedSites> places;
    // As loaded, until the simulation takes them.
    std::optional<sim::ObjectsState> objects;
    std::uint64_t tick = 0;
    // Keeps other processes out. Declared before the store, so that it is
    // released after the store closes.
    std::optional<files::FileLock> claim;
    std::unique_ptr<store::Store> store;
    std::unique_ptr<places::SiteStorage> stored_sites;
    // Maps each site to the columns it was last stored under. `unsaved` is
    // since the last save, and `changed` since the world was opened.
    std::map<std::uint32_t, std::vector<world::Sector>> unsaved_sites;
    std::map<std::uint32_t, std::vector<world::Sector>> changed_sites;
    std::optional<world::Cell> start;
    // Mixed into the passwords of accounts (account/account.h).
    account::Realm realm{};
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
std::optional<OpenedWorld> open_world(const land::MapLand& map, const WorldSetup& setup,
                                      bool* already_open = nullptr);

class Host final : public session::Game {
public:
    // `world` is only given for the world scene. `bot` plays for everyone, in
    // a level of its own. Remote clients build the level from `recipe`.
    Host(world::Level level, std::optional<WorldState> world,
         std::shared_ptr<const land::MapLand> map, bool bot, Recipe recipe = {},
         sim::Kinds kinds = game::load_kinds());
    ~Host() override;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    Host(Host&&) = delete;
    Host& operator=(Host&&) = delete;

    void set_server(session::Server& server) override;
    [[nodiscard]] Simulation& get_simulation() override {
        return *simulation_;
    }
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
    [[nodiscard]] Rules get_rules() const override;
    void finish_tick() override;

private:
    // A player in the game, and the character they play.
    struct ActivePlayer {
        places::Player player;
        session::ClientId client = 0;
        Seat seat = 0;
        sim::CharacterId character = 0;
        // The character is not in the simulation, and `kept` has it and what
        // it holds.
        bool out_of_world = false;
        sim::CharacterObjects kept;
        std::optional<bot::Walker> walker;
        std::uint64_t ticks = 0;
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
        std::uint64_t until_tick = 0;
    };

    [[nodiscard]] bool has_accounts() const {
        return world_ && world_->store;
    }
    [[nodiscard]] std::optional<account::Account> load_account(std::string_view name) const;
    [[nodiscard]] std::optional<account::Account> get_account(session::ClientId client,
                                                              Seat seat) const;
    [[nodiscard]] bool has_permission(session::ClientId client, Seat seat,
                                      std::string_view flag) const;
    void log_in(session::ClientId client, const Login& login);
    void save_account(const account::Account& account);
    [[nodiscard]] std::uint64_t get_new_number(const std::vector<CharacterInfo>& all) const;
    // Returns the reason a player may not join, which may be empty, or nothing
    // if they may. Sets `name` for a new character.
    [[nodiscard]] std::optional<std::string> check_join(session::ClientId client,
                                                        const Join& request,
                                                        const std::vector<CharacterInfo>& all,
                                                        std::string& name) const;

    [[nodiscard]] ActivePlayer* find_player_in_seat(session::ClientId client, Seat seat);
    [[nodiscard]] std::vector<CharacterInfo> load_characters() const;
    [[nodiscard]] std::vector<CharacterInfo> load_characters(const account::Account& account) const;
    void join_player(session::ClientId client, const Join& request);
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
    // Outside a saved world, puts the level's own objects back where they
    // started.
    void put_back_objects(sim::CharacterId character);
    // Moves the character as if it were new. Outside a saved world this also
    // resets what it held, and the whole level if nobody else is playing.
    void move_player(ActivePlayer& active, const world::Position& feet);
    // Does not wait for the disk.
    void save();
    [[nodiscard]] const std::map<std::uint32_t, places::KnownSite>& get_sites() const;
    [[nodiscard]] std::uint64_t get_stamp(std::uint32_t number) const;
    struct ClientSites;
    [[nodiscard]] bool make_site(std::uint32_t number, const places::Placement& placement);
    void add_coming_site(std::uint32_t number, const places::Placement& placement, bool is_new);
    [[nodiscard]] bool is_placed(const places::KnownSite& site) const;
    void finish_coming_sites();
    void finish_site(std::uint32_t number);
    void load_sites_near(const world::Position& at);
    void load_sites_near_players();
    // Sends each client the sites that its players can see.
    void send_sites();
    void send_sites_to(session::ClientId client, ClientSites& sites);
    void update_ground();
    void replace_site(std::uint32_t number, std::uint64_t seed);
    void remove_site(std::uint32_t number);
    void clear_site(const places::KnownSite& site);
    void handle_rule_messages();
    [[nodiscard]] ActivePlayer* find_named_player(const sim::Message& message,
                                                  std::string_view name);
    void update_trail(ActivePlayer& active);

    // Declared first so that it is destroyed last: other members read from it.
    std::shared_ptr<const land::MapLand> map_;
    // The land has a hole at each site.
    world::Level level_;
    Recipe recipe_;
    std::optional<WorldState> world_;
    session::Server* server_ = nullptr;
    std::map<session::ClientId, ClientInfo> clients_;
    bool bot_;
    // Sites that are placed or replaced at a later tick, with their new
    // dungeon.
    struct ComingSite {
        places::Placement placement;
        std::uint64_t due_tick = 0;
        bool is_new = true;
    };
    std::map<std::uint32_t, ComingSite> coming_sites_;
    SiteMaker site_maker_;
    // A site gets a new stamp when it is placed or replaced, and has none if it
    // was only loaded.
    std::map<std::uint32_t, std::uint64_t> site_stamps_;
    // Raised whenever any site changes.
    std::uint64_t last_stamp_ = 0;
    struct FollowerSites {
        std::map<std::uint32_t, std::uint64_t> wanted; // with their stamps
        std::map<std::uint32_t, places::Placement> coming;
    };
    [[nodiscard]] FollowerSites find_follower_sites(const std::vector<PartId>& parts) const;
    // The sites that a client simulates and draws, by stamp, and the seeds of
    // those it was told may come.
    struct ShownSite {
        std::uint64_t stamp = 0;
        bool whole = false;

        bool operator==(const ShownSite&) const = default;
    };
    struct ClientSites {
        std::map<std::uint32_t, std::uint64_t> followed;
        std::map<std::uint32_t, std::uint64_t> announced;
        std::vector<PartId> followed_parts;
        std::uint64_t followed_stamp = 0;
        std::map<std::uint32_t, ShownSite> shown;
        std::vector<world::Cell> positions;
        std::uint64_t shown_stamp = 0;
    };
    std::map<session::ClientId, ClientSites> client_sites_;
    std::uint64_t ticks_since_save_ = 0;
    physics::Runtime runtime_;
    std::map<std::string, LoginDelay, std::less<>> login_delays_;
    std::unique_ptr<ColumnStore> columns_;
    std::unique_ptr<sim::Simulation> simulation_;
    // In the order they joined.
    std::vector<std::unique_ptr<ActivePlayer>> players_;
    // The paths of saved players who are not playing.
    std::map<std::uint64_t, places::Trail> absent_trails_;
    // Declared last so that it is destroyed first: its background work reads
    // the land.
    class PlannerWorld;
    std::unique_ptr<PlannerWorld> planner_world_;
    std::unique_ptr<Planner> planner_;
};

[[nodiscard]] std::unique_ptr<session::Game> create_host(world::Level level,
                                                         std::optional<WorldState> world,
                                                         std::shared_ptr<const land::MapLand> map,
                                                         bool bot, Recipe recipe = {},
                                                         sim::Kinds kinds = game::load_kinds());

} // namespace game
