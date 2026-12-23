#pragma once

#include "account/account.h"
#include "bot/walker.h"
#include "files/files.h"
#include "game/contents.h"
#include "game/seam.h"
#include "game/shelf.h"
#include "land/land.h"
#include "land/map_land.h"
#include "physics/runtime.h"
#include "places/journey.h"
#include "places/places.h"
#include "places/site.h"
#include "places/trail.h"
#include "session/server.h"
#include "sim/sim.h"
#include "store/store.h"
#include "work/work.h"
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

// The game's own half of a host: the world as it goes on and all that is
// kept of it, who plays in it and as what, and every rule there is. The
// machinery of a session runs it (session/server.h): it steps the
// simulation here, asks this what clients ask of the game, and says to them
// what this asks it to.
//
// Every machine that plays the same world has to step it the same, so
// nothing here draws, hears a device or reads the clock. What is only seen,
// the camera and anything else that moves on screen without changing what
// happens, goes on in the client, as often as it draws.
namespace game {

// What the world has beside its level: what has been placed in it, what
// had been unlocked in it when it was opened; the store that and its
// players are kept in, if they are kept, with how many of the sites placed
// are in it; and where a new character comes into it, if that was asked
// for. Each is where it is for as long as the host is.
struct WorldState {
    std::unique_ptr<places::Places> places;
    // The things as they were kept, until the simulation has them.
    std::optional<sim::ThingsKept> things;
    // What keeps every other host out of the store, given up after it is
    // closed.
    std::optional<files::Claim> claim;
    std::unique_ptr<store::Store> store;
    // Where the places read the sites that are kept from, as they are
    // wanted: the store.
    std::unique_ptr<places::SitesKept> sites_kept;
    // The sites that have been placed, changed or taken away since the
    // world was last kept, by number, each with the columns it was kept as
    // being over until then; and since it was opened, which are given
    // again if something could not be written.
    std::map<std::uint32_t, std::vector<world::Sector>> unkept_sites;
    std::map<std::uint32_t, std::vector<world::Sector>> changed_sites;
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

// The world as it is kept, and its level: the land of the map.
struct Opened {
    WorldState state;
    world::Level level;
};

// Reads what has been placed and unlocked in the world from where it is
// kept, or begins it anew. Nobody is in it yet: a host has players join.
// Nothing, and says why, if what is kept cannot be read, or there is no
// land there; or if it is open already, here or in another program, since
// each would write over what the other keeps: then `taken` is made true.
std::optional<Opened> open_world(const land::MapLand& map, const WorldSetup& setup,
                                 bool* taken = nullptr);

class Host final : public session::Game {
public:
    // The game of a host of `level`, with nobody in it yet; in the world
    // scene with `world` round it, its land made from `map`, which is kept
    // for as long as this is. With `bot`, a bot plays for every player, and
    // what they ask of their characters is not heard.
    //
    // `made_from` is what the level was made from, if something that
    // makes levels made it: a client on another machine is told that, and
    // makes the level itself.
    // `kinds` are the rules of the kinds of thing there are: the game's own
    // unless told otherwise.
    Host(world::Level level, std::optional<WorldState> world,
         std::shared_ptr<const land::MapLand> map, bool bot, Recipe made_from = {},
         sim::Kinds kinds = game::kinds());
    // The world is kept as this goes, where it is kept.
    ~Host() override;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    Host(Host&&) = delete;
    Host& operator=(Host&&) = delete;

    void run_by(session::Server& server) override;
    [[nodiscard]] Simulation& simulation() override {
        return *simulation_;
    }
    // A client that comes is told the level, and whether it has to say
    // who it is. What has been placed in it, it is told as its players
    // come near.
    //
    // A host that keeps a world keeps accounts in it. A player is let in
    // only once their seat has said which account is theirs, with the
    // proof of its password; then only that account's characters are
    // listed and played, a new character has a name no other has and is
    // the account's, and only an account flagged for it may do what others
    // may not, as to fly. The players of a client that is whoever runs the
    // host say who they are like any others, but may do everything.
    void came(session::ClientId client) override;
    void went(session::ClientId client) override;
    // What is asked of the game is done at once: players join and leave,
    // the characters are listed, a character is put somewhere.
    //
    // A player joins as a character that is kept where it was, holding
    // what it held; or as a new one, which comes into the world beside the
    // player who has been in longest, or with nobody in, where the world
    // was asked to begin, the first character at a place chosen on the
    // world that is kept in assets and every other somewhere chosen by
    // chance. In a level on its own every character is new and comes in
    // at the level's start.
    void asked(session::ClientId client, const session::Asked& asked) override;
    // A client's own simulation has the sites over the parts it holds,
    // and no others.
    [[nodiscard]] std::vector<Change> holding(session::ClientId client,
                                              const std::vector<Where>& parts, bool anew) override;
    [[nodiscard]] std::vector<std::vector<Where>>
    parts(const std::vector<std::vector<Entity>>& players) const override;
    void asks(Inputs& inputs) override;
    [[nodiscard]] Rules rules() const override;
    void ticked() override;

private:
    // A player who is in: the character they play, as it is kept, and
    // their way through the world, in a world; their seat and which
    // character of the simulation is theirs; what they ask of it in the
    // next tick; and what is followed of it from tick to tick.
    struct Playing {
        places::Player player;
        std::unique_ptr<places::Journey> journey;
        // Whose player it is, and their seat there.
        session::ClientId client = 0;
        Seat seat = 0;
        sim::CharacterId character = 0;
        // Whether the character has been taken out of the world, as it is
        // on its way to being put somewhere else or kept: it is away from
        // the simulation, `player` has where it stood, and `holding` all
        // it held, which went out with it.
        bool lifted = false;
        // What the character holds: as it was kept, until the character
        // is put in; and as it went out with it, while it is lifted.
        std::vector<sim::Thing> holding;
        std::optional<bot::Walker> walker;
        // Where their way had got to when the client was last told.
        std::optional<Going> going;
        // The next site of their way, while it is being looked for.
        work::Aside<std::optional<places::SiteAndWay>> searching;
        // How many ticks it has been followed for.
        std::uint64_t ticks = 0;
    };

    // What is known of a client: the name of the account each of its
    // seats has said is its own; and how many times it has said one
    // wrongly.
    struct Known {
        std::map<Seat, std::string> accounts;
        int denied = 0;
    };
    // An account that has been given wrong proofs: how many, one after
    // another, and the tick until which no proof for it is looked at. It
    // is whoever's the tries were: closing a connection and opening
    // another does not begin again.
    struct Slowed {
        std::uint64_t wrong = 0;
        std::uint64_t until = 0;
    };

    // Whether the host keeps accounts; the client a link is of; the
    // account a seat of a client's has said is its own, as it is kept now,
    // if it has said one; and whether a seat may do what only some may.
    [[nodiscard]] bool keeps_accounts() const {
        return world_ && world_->store;
    }
    [[nodiscard]] std::optional<account::Account> kept_account(std::string_view name) const;
    [[nodiscard]] std::optional<account::Account> account_of(session::ClientId client,
                                                             Seat seat) const;
    [[nodiscard]] bool may(session::ClientId client, Seat seat, std::string_view flag) const;
    void login(session::ClientId client, const Login& login);
    void keep_account(const account::Account& account);
    [[nodiscard]] std::uint64_t new_number(const std::vector<Character>& all) const;
    // Why a client's player may not join as what was asked, in a word of
    // Refused's, or as a word of no meaning; nothing if they may. `name` is
    // then what a new character is to be called.
    [[nodiscard]] std::optional<std::string> why_not(session::ClientId client, const Join& asked,
                                                     const std::vector<Character>& all,
                                                     std::string& name) const;

    [[nodiscard]] Playing* in_seat(session::ClientId client, Seat seat);
    // The characters there are; and those of them that are an account's.
    [[nodiscard]] std::vector<Character> characters() const;
    [[nodiscard]] std::vector<Character> characters(const account::Account& account) const;
    void join(session::ClientId client, const Join& asked);
    // What changes the simulation between ticks: each is done, and is put
    // down to be told to the clients that follow.
    // Something done to the simulation, with the columns it had to do
    // with, or nothing of what every follower does (session::Server::did).
    void did(Change change, std::optional<std::vector<Where>> touched);
    // The column a character is over; and the groups of columns at the
    // far side of the portals near a column, added to some.
    [[nodiscard]] Where over(sim::CharacterId character) const;
    void through(Where column, const std::map<Where, std::size_t>& group_of,
                 std::set<std::size_t>& groups) const;
    void add_character(sim::CharacterId id, const world::Position& spawn,
                       std::vector<sim::Thing> holding);
    [[nodiscard]] std::vector<sim::Thing> remove_character(sim::CharacterId id);
    void mode_character(sim::CharacterId id, std::uint8_t modes);
    // Says something to the partition over a place; and several things, in
    // order.
    void hear(Heard heard);
    void hear_all(std::vector<Heard> heard);
    // Has there be a baddie on the land a little way from a place, where
    // there is land. For now this is all that puts one in the world: one
    // for each new character, near where it begins.
    void put_baddie(const world::Position& near);
    [[nodiscard]] std::unique_ptr<places::Journey> journey_of(places::Player& player);
    // A new character's place in the world, with its way placed ahead of
    // it: beside whoever has been in longest, or where the world begins.
    // The numbers of the sites placed for it.
    [[nodiscard]] std::vector<std::uint32_t> begin(Playing& playing);
    void leave(session::ClientId client, Seat seat);
    // Takes a player's character out of the simulation, if it is in it.
    void lift(Playing& playing);
    // Where a player's character is, or where it stood when it was lifted.
    [[nodiscard]] world::Position feet(const Playing& playing) const;
    // Whether a place is clear of every character but a player's own, for
    // one to be put there.
    [[nodiscard]] bool clear_of_others(const Playing& playing, const world::Position& at) const;
    // In a level on its own, gives what a character holds of the level's own
    // things back to it, to lie where they lay as it began.
    void lay_back(sim::CharacterId character);
    // Puts a player's character down at `feet` as one new to the world: in
    // the world scene, holding what it held; in a level on its own, with
    // what it held back where it lay, and with nobody else in, everything
    // the level began with there again.
    void start_again(Playing& playing, const world::Position& feet);
    // In the world scene, keeps what has been placed, the things and every
    // player who is in, if they are kept: gives them to the store, which
    // writes them behind.
    void keep();
    // The sites of the world that are here, by number: those that have
    // been wanted since it was opened. None outside the world scene.
    [[nodiscard]] const std::map<std::uint32_t, places::PlacedSite>& sites() const;
    struct Sees;
    // Has the sites that are here stand in the land and the simulation;
    // and one that has just been placed be kept and told to the
    // simulation. Has the sites that are kept near a place, or near every
    // character, be here.
    void stand_sites();
    void site_placed(std::uint32_t number);
    void look_near(const world::Position& at);
    void look_round();
    // Tells each client what it is to show of the sites, where that has
    // changed; and one client, by where its characters now are.
    void show_sites();
    void show_sites_to(session::ClientId client, Sees& sees);
    // The land has a hole over each site there is; a site is changed, to
    // have another dungeon in the same place; and one is taken away. Its
    // keys and doors that lie go with what it was.
    void hole_land();
    void change_site(std::uint32_t number, std::uint64_t seed);
    void take_site(std::uint32_t number);
    void forget_site(const places::PlacedSite& site);
    // What the rules of the simulation said to the world in the tick just
    // taken; and of that, one more site asked for along a player's way,
    // and a player's character said to have been through a site.
    void hear_rules();
    [[nodiscard]] Playing* named_in(const sim::Message& message, std::string_view name);
    void place_along(const sim::Message& asked);
    void went_through(const sim::Message& said);
    void tell_going(Playing& playing);
    void follow(Playing& playing);
    void look_for_next(Playing& playing);
    void place_what_was_found(Playing& playing);

    // The land of the map that the level's land is made from, if it is made
    // from one. It comes before everything that uses it, so that it is the
    // last of them to go.
    std::shared_ptr<const land::MapLand> map_;
    // The level as the host has it: with a hole in its land over each site
    // that has been placed.
    world::Level level_;
    Recipe made_from_;
    std::optional<WorldState> world_;
    // The server this is run by, once it has said; and what is known
    // of each client.
    session::Server* server_ = nullptr;
    std::map<session::ClientId, Known> known_;
    bool bot_;
    // The sites that stand in the world, with a hole in the land and
    // ground in the simulation, each with a stamp that no site has had
    // before, which it has until it is changed.
    std::map<std::uint32_t, std::uint64_t> standing_;
    // The last stamp given: it goes up whenever any site comes to stand,
    // is changed or is taken away.
    std::uint64_t last_stamp_ = 0;
    // What a client has of the sites. Those its own simulation has, each
    // by the stamp it had when the client was told to put it; with the
    // parts it held, and the last stamp there was, when those were last
    // looked at. And those it is shown, each by its stamp and whether it
    // is shown whole; with where the client's players' characters were,
    // and the last stamp there was, when what it is shown was last looked
    // at.
    struct Shown {
        std::uint64_t stamp = 0;
        bool whole = false;

        bool operator==(const Shown&) const = default;
    };
    struct Sees {
        std::map<std::uint32_t, std::uint64_t> follows;
        std::vector<Where> parts;
        std::uint64_t followed_as_of = 0;
        std::map<std::uint32_t, Shown> shown;
        std::vector<world::Cell> from;
        std::uint64_t as_of = 0;
    };
    std::map<session::ClientId, Sees> sees_;
    physics::Runtime runtime_;
    // What is simulated: the players' characters, on the level's ground.
    // The columns at rest, which the simulation asks for as they wake.
    // The accounts that have been given wrong proofs, by name, until one
    // is given the right one.
    std::map<std::string, Slowed, std::less<>> slowed_;
    std::unique_ptr<Shelf> shelf_;
    std::unique_ptr<sim::Simulation> simulation_;
    // The players who are in, in the order they joined: each stays where it
    // is, since its way through the world is told which player it is for.
    std::vector<std::unique_ptr<Playing>> playing_;
    // Sites still being looked for, for players who have left: what they
    // find is not placed. They are let go once they are done, since letting
    // go of one that is being done waits for it.
    std::vector<work::Aside<std::optional<places::SiteAndWay>>> abandoned_;
};

// The game's half of a host, for a server to run.
[[nodiscard]] std::unique_ptr<session::Game>
host(world::Level level, std::optional<WorldState> world, std::shared_ptr<const land::MapLand> map,
     bool bot, Recipe made_from = {}, sim::Kinds kinds = game::kinds());

} // namespace game
