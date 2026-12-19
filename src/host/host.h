#pragma once

#include "account/account.h"
#include "bot/walker.h"
#include "host/link.h"
#include "physics/runtime.h"
#include "sim/sim.h"
#include "store/store.h"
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
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The host: the world as it goes on, a tick at a time, and all that is kept
// of it. There is always one. A player's program has its own when it plays
// by itself, and reaches it over a link in memory (host/link.h); the same
// link is to reach a host on another machine. What a client knows of the
// world it has been told over the link, and what it wants it asks there.
//
// Every machine that plays the same world has to step it the same, so
// nothing here draws, hears a device or reads the clock. What is only seen,
// the camera and anything else that moves on screen without changing what
// happens, goes on in the client, as often as it draws.
namespace host {

// How far the finest blocks of a land are drawn from what the camera looks
// at, in cells: 384 m. Each size after reaches twice as far.
constexpr std::int32_t kLandReach = 768;

// Where the first character comes into the world, and the land of the
// world scene is made round, when nobody says where: in dry country of
// flat-topped hills and canyons on the world that is kept in assets,
// 16,347 km west and 7,197 km north of its middle.
constexpr world::Cell kWorldStart(-32'694'200, 0, -14'393'400);

// The ground of a land for whichever chunk is asked for: blocks of the
// made-up land, and of the land of a map the surface that is drawn of it.
// The land is read as it is when the ground is made, holes and all, and
// must outlive the ground.
sim::Ground land_ground_of(const world::Land& land);

// What has been placed in the world near a square, for a simulation. The
// places must outlive what is given back.
sim::Nearby placed_near(const world::Places& places);

// What the world has beside its level: what has been placed in it, what
// had been unlocked in it when it was opened; the store that and its
// players are kept in, if they are kept, with how many of the sites placed
// are in it; and where a new character comes into it, if that was asked
// for. Each is where it is for as long as the host is.
struct WorldState {
    std::unique_ptr<world::Places> places;
    world::Unlocked unlocked;
    std::unique_ptr<store::Store> store;
    // How many of the sites are kept, as far as is known; and how many
    // were when the world was opened, which are kept for certain.
    std::size_t kept_sites = 0;
    std::size_t opened_sites = 0;
    std::optional<world::Cell> start;
    // The world's own number, which the passwords of its accounts are
    // worked with (account/account.h): made when the world is.
    account::Realm realm{};
};

// How the world is opened: where a new character comes into it, if that is
// asked for and nobody is playing for it to come in beside; the folder the
// world and its characters are kept in, if they are kept, in a store in the
// folder called world there (store/store.h; ersatsz-store shows what is in
// it); and the land's blocks, as world::mapped_land takes them.
struct WorldSetup {
    std::optional<world::Cell> start;
    std::optional<std::filesystem::path> keep;
    int block = 4;
    int levels = 11;
};

// The world as it is kept in a folder now, as text (see store/dump.h), to
// be shown or played again: all but what its accounts' passwords are known
// by, so that whoever has the text has not those, and whoever plays it
// again is any account they say. Nothing if none is kept there. And the other way: keeps in a
// folder the world that such text is, beside any there is there already; false if the text is no
// world's, or it cannot be kept there.
[[nodiscard]] std::string kept_world(const std::filesystem::path& keep);
[[nodiscard]] bool keep_world(const std::filesystem::path& keep, std::string_view world);

// The world as it is kept, and its level: the land of the map.
struct Opened {
    WorldState state;
    world::Dungeon level;
};

// Reads what has been placed and unlocked in the world from where it is
// kept, or begins it anew. Nobody is in it yet: a host has players join.
// Nothing, and says why, if what is kept cannot be read, or there is no
// land there.
std::optional<Opened> open_world(const world::MapLand& map, const WorldSetup& setup);

class Host {
public:
    // A host of `level`, with nobody in it yet; in the world scene with
    // `world` round it, its land made from `map`, which the host keeps for
    // as long as it is. With `bot`, a bot plays for every player, and what
    // they ask of their characters is not heard. The client is told the
    // level and what has been placed in it.
    //
    // `made_from` is what the level was made from, if something that
    // makes levels made it: a client on another machine is told that, and
    // makes the level itself.
    Host(world::Dungeon level, std::optional<WorldState> world,
         std::shared_ptr<const world::MapLand> map, bool bot, Recipe made_from = {});
    // The world is kept as the host goes, where it is kept: with each
    // character where it has been asked to be put and has not been yet, if
    // it has been asked.
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    Host(Host&&) = delete;
    Host& operator=(Host&&) = delete;

    // The way to the host for its first client, which is in its own
    // program.
    [[nodiscard]] const std::shared_ptr<Link>& link() const {
        return clients_.front().link;
    }

    // Another client's way to the host. It is told the level and what has
    // been placed in it, as the first was, and whether it has to say who
    // it is.
    //
    // A host that keeps a world keeps accounts in it. A player is let in
    // only once their seat has said which account is theirs, with the
    // proof of its password; then only that account's characters are
    // listed and played, a new character has a name no other has and is
    // the account's, and only an account flagged for it may do what others
    // may not, as to fly. The players of a `trusted` client say who they
    // are like any others, but may do everything: it is whoever runs the
    // host, as the first client is, in the host's own program.
    [[nodiscard]] std::shared_ptr<Link> connect(bool trusted = false);

    // A client has gone, and its link with it: its players leave, each
    // kept as one who leaves is, and it is told nothing more. Not the
    // first client, which is the host's own program's.
    void disconnect(const Link& link);

    // How many players are in.
    [[nodiscard]] std::size_t players() const {
        return playing_.size();
    }

    // Takes what each client has asked, in order. What is asked of a character is
    // for the next tick; everything else is done at once: players join and
    // leave, the characters are listed, a character is put somewhere. A
    // client in the host's own program has it hear as soon as it has asked
    // for something it goes on from.
    //
    // A player joins as a character that is kept where it was, holding
    // what it held; or as a new one, which comes into the world beside the
    // player who has been in longest, or with nobody in, where the world
    // was asked to begin, the first character at a place chosen on the
    // world that is kept in assets and every other somewhere chosen by
    // chance. In a level on its own every character is new and comes in
    // at the level's start.
    void hear();

    // One tick, having heard what was asked. Characters are solid to each
    // other. In the world scene, a second at a time, where each character
    // is goes on its player's trail; when it goes into the dungeon it was
    // to go into, or comes out of the way out of one, the next site is
    // looked for, aside while the world goes on, and the world is kept;
    // and once one has been found, it is placed, and the client told.
    void tick();

    // The simulation the players' characters are in. A client in the
    // host's own program draws from it as it stands: there is nothing
    // between them for the client to make up for with a simulation of its
    // own.
    [[nodiscard]] const sim::Simulation& simulation() const {
        return *simulation_;
    }

private:
    // A player who is in: the character they play, as it is kept, and
    // their way through the world, in a world; their seat and which
    // character of the simulation is theirs; what they ask of it in the
    // next tick; and what is followed of it from tick to tick.
    struct Playing {
        world::Player player;
        std::unique_ptr<world::Journey> journey;
        // Whose player it is, and their seat there.
        Link* client = nullptr;
        Seat seat = 0;
        sim::CharacterId character = 0;
        // Whether the character has been taken out of the world, to fly:
        // the simulation does not have it, and `player` has where it stood
        // and the keys it holds.
        bool lifted = false;
        // What they ask of it in the next tick; or, from a client that
        // says which tick it means, what is asked for each tick to come,
        // the last tick whose asking was taken, what was asked then, and
        // for how many ticks that has been gone on with since.
        sim::Input input;
        bool stamped = false;
        std::map<std::uint64_t, sim::Input> ahead;
        std::uint64_t taken_to = 0;
        sim::Input held;
        int held_for = 0;
        std::optional<bot::Walker> walker;
        // Where their way had got to when the client was last told.
        std::optional<Going> going;
        // The next site of their way, while it is being looked for.
        std::future<std::optional<world::SiteAndWay>> searching;
        // How many times the character had gone through a portal at the
        // last tick, and how many ticks it has been followed for.
        std::uint32_t portals = 0;
        std::uint64_t ticks = 0;
    };

    // A client: its link, and for one that follows the simulation, how
    // many of the changes since the last tick it need not be told, since
    // they had been made when it was told how the simulation stood.
    //
    // One that is told again keeps the ticks it has not said it has; and
    // how far ahead it has said it has looked, once it has.
    struct Client {
        std::shared_ptr<Link> link;
        bool follows = false;
        std::size_t knows = 0;
        bool again = false;
        std::deque<Ticked> unsaid;
        // Which of those is told again next.
        std::size_t again_at = 0;
        std::optional<std::uint64_t> ahead;
        // Whether it is whoever runs the host; the name of the account
        // each of its seats has said is its own; and how many times it
        // has said one wrongly.
        bool trusted = false;
        std::map<Seat, std::string> accounts;
        int denied = 0;
    };

    // Whether the host keeps accounts; the client a link is of; the
    // account a seat of a client's has said is its own, as it is kept now,
    // if it has said one; and whether a seat may do what only some may.
    [[nodiscard]] bool keeps_accounts() const {
        return world_ && world_->store;
    }
    [[nodiscard]] Client* client_of(const Link& link);
    [[nodiscard]] std::optional<account::Account> kept_account(std::string_view name) const;
    [[nodiscard]] std::optional<account::Account> account_of(const Client& client, Seat seat) const;
    [[nodiscard]] bool may(const Client& client, Seat seat, std::string_view flag) const;
    void login(Client& client, const Login& login);
    void keep_account(const account::Account& account);
    [[nodiscard]] std::uint64_t new_number(const std::vector<Character>& all) const;
    // Why a client's player may not join as what was asked, in a word of
    // Refused's, or as a word of no meaning; nothing if they may. `name` is
    // then what a new character is to be called.
    [[nodiscard]] std::optional<std::string> why_not(const Client& client, const Join& asked,
                                                     const std::vector<Character>& all,
                                                     std::string& name) const;

    [[nodiscard]] Playing* in_seat(const Link& client, Seat seat);
    void hear(Client& client);
    [[nodiscard]] bool hear_player(Link& link, const Asked& asked);
    void hear_input(Playing& playing, const Input& input) const;
    void hear_follower(Client& client, const Asked& asked);
    // What is asked of a player's character in the tick that leaves the
    // simulation at `tick`.
    [[nodiscard]] sim::Input asked_of(Playing& playing, std::uint64_t tick) const;
    static void tell_again(Client& client, Ticked ticked);
    // Tells the clients that follow of the tick just taken.
    void tell_tick(const sim::Inputs& inputs, const sim::Rules& rules);
    // The characters there are; and those of them that are an account's.
    [[nodiscard]] std::vector<Character> characters() const;
    [[nodiscard]] std::vector<Character> characters(const account::Account& account) const;
    void join(Link& client, const Join& asked);
    // What changes the simulation between ticks: each is done, and is put
    // down to be told to the clients that follow.
    void add_character(sim::CharacterId id, const world::Position& spawn,
                       std::vector<std::uint64_t> keys);
    void remove_character(sim::CharacterId id);
    void carry_locks(std::vector<std::uint64_t> taken, std::vector<std::uint64_t> opened);
    [[nodiscard]] std::unique_ptr<world::Journey> journey_of(world::Player& player);
    // A new character's place in the world, with its way placed ahead of
    // it: beside whoever has been in longest, or where the world begins.
    void begin(Playing& playing);
    void leave(const Link& client, Seat seat);
    // Takes a player's character out of the simulation, if it is in it.
    void lift(Playing& playing);
    // Where a player's character is, or where it stood when it was lifted.
    [[nodiscard]] world::Position feet(const Playing& playing) const;
    // Whether a place is clear of every character but a player's own, for
    // one to be put there.
    [[nodiscard]] bool clear_of_others(const Playing& playing, const world::Position& at) const;
    // In a level on its own, has keys lie where they lay again.
    void put_back(const std::vector<std::uint64_t>& keys);
    // Puts a player's character down at `feet` as one new to the world: in
    // the world scene, holding the keys it held; in a level on its own,
    // with none, and every key back where it lay and every door shut.
    void start_again(Playing& playing, const world::Position& feet);
    // In the world scene, keeps what has been placed and unlocked and every
    // player who is in, if they are kept: gives them to the store, which
    // writes them behind.
    void keep();
    // The sites that have been placed in the world, oldest first: none
    // outside the world scene.
    [[nodiscard]] const std::deque<world::PlacedSite>& sites() const;
    void hole_new_sites();
    static void tell_going(Playing& playing);
    void came_through_portal(Playing& playing);
    void follow(Playing& playing);
    void look_for_next(Playing& playing);
    void place_what_was_found(Playing& playing);

    // The land of the map that the level's land is made from, if it is made
    // from one. It comes before everything that uses it, so that it is the
    // last of them to go.
    std::shared_ptr<const world::MapLand> map_;
    // The level as the host has it: with a hole in its land over each site
    // that has been placed.
    world::Dungeon level_;
    Recipe made_from_;
    std::optional<WorldState> world_;
    // The clients, the first in the host's own program. A link stays where
    // it is: players are known by theirs.
    std::vector<Client> clients_;
    bool bot_;
    // How many of the sites placed have a hole in the level's land, and
    // have been told to the clients.
    std::size_t holed_ = 0;
    // What has been done to the simulation since the last tick, in order.
    std::vector<Change> changes_;
    physics::Runtime runtime_;
    // What is simulated: the players' characters, on the level's ground.
    std::unique_ptr<sim::Simulation> simulation_;
    // The players who are in, in the order they joined: each stays where it
    // is, since its way through the world is told which player it is for.
    std::vector<std::unique_ptr<Playing>> playing_;
    // The number of the last character put into the simulation.
    sim::CharacterId last_character_ = 0;
    // Sites still being looked for, for players who have left: what they
    // find is not placed. They are let go once they are done, since letting
    // one go waits for it.
    std::vector<std::future<std::optional<world::SiteAndWay>>> abandoned_;
};

} // namespace host
