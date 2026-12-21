#pragma once

#include "account/account.h"
#include "game/carried.h"
#include "game/level.h"
#include "session/said.h"
#include "world/dungeon.h"
#include "world/places.h"
#include "world/position.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the game itself says between a host and a client: who plays, as
// what, and what the world is. The machinery of a session carries these
// without reading them (session/said.h).
//
// A host that keeps a world keeps accounts in it, and every player there
// has one: a name and a password (account/account.h), which a seat says
// before anything else is asked for it. Who plays is a character of that
// account's, each with a name of its own that no other character on the
// host has: one the host keeps, or a new one. A host that keeps nothing
// has no accounts, and every character there is new and has no name.
namespace game {

using session::Seat;

// ---- What a client asks ----

// Which characters there are for a seat to play: on a host that keeps
// accounts, those of the account the seat has said is its own.
struct List {
    static constexpr std::string_view kName = "list";
    Seat seat = 0;
};

// A player joining, in a seat no player of the client's is in: as the
// character kept under a number, which the host gave it; or as a new one,
// called `name` on a host that keeps accounts, which is the account's from
// then on.
struct Join {
    static constexpr std::string_view kName = "join";
    Seat seat = 0;
    std::optional<std::uint64_t> character;
    std::string name;
};

// A player leaving: their character goes out of the world, and is kept.
// The seat is nobody's from then on, whether anyone was playing in it or
// had only said who they were: whoever sits there next says who they are.
struct Leave {
    static constexpr std::string_view kName = "leave";
    Seat seat = 0;
};

// A player's character put in a mode of the simulation's, or taken out of
// it (sim::kFlying and the like): a way of getting about and looking at
// things while the game is made, and not part of the game. It is not what
// a player asks in a tick, but something said to the host once, as a
// command would be, which the host does or does not let.
struct Mode {
    static constexpr std::string_view kName = "mode";
    Seat seat = 0;
    std::uint8_t mode = 0;
    bool on = false;
};

// A player's character put down at `feet`, as one new to the world there.
struct Place {
    static constexpr std::string_view kName = "place";
    Seat seat = 0;
    world::Position feet;
};

// Who the player in a seat is: the name of an account, and the proof that
// goes with its password (account/account.h). A name the host has not
// heard makes an account with that proof. Asked of a host that keeps
// accounts, for a seat nobody is playing in, before anything else is asked
// for it; asked again, the seat is another account's.
struct Login {
    static constexpr std::string_view kName = "login";
    Seat seat = 0;
    std::string name;
    account::Proof proof{};
};

// ---- What a client is told ----

// The first thing told to a client: the level the players are in, as it is
// before anything has been placed in it, and what it is made from, if
// something that makes levels made it (host/level.h). Between machines
// only the recipe goes, and the client makes the level.
struct World {
    static constexpr std::string_view kName = "world";
    Recipe made_from;
    world::Dungeon level;
};

// Told after the level: whether the host keeps accounts, and its realm if
// it does. One that does lets a player in only once their seat has said
// who they are (Login), and only as one of that account's characters,
// whichever client they are of.
struct Accounts {
    static constexpr std::string_view kName = "accounts";
    bool kept = false;
    account::Realm realm{};
};

// The player in a seat is who they said: the account's name as it is kept,
// and what it is let do that others are not. Or they are not: the name is
// no name, the proof is not the account's, or someone is playing in the
// seat.
struct LoggedIn {
    static constexpr std::string_view kName = "logged_in";
    Seat seat = 0;
    std::string name;
    std::vector<std::string> flags;
};
struct Denied {
    static constexpr std::string_view kName = "denied";
    Seat seat = 0;
    // The proof was not looked at: there have been wrong ones for the
    // account, and it is to be tried again after a while.
    bool wait = false;
};

// A character there is to play: the number it is kept under and its name,
// how many sites it has been through, how many seconds it has been played,
// and whether someone is playing it now.
struct Character {
    std::uint64_t number = 0;
    std::string name;
    std::size_t done = 0;
    std::uint32_t played = 0;
    bool playing = false;
};

// The characters there are for a seat, lowest number first: what was asked
// for with List.
struct Characters {
    static constexpr std::string_view kName = "characters";
    Seat seat = 0;
    std::vector<Character> characters;
};

// A player has joined: which character they play, by number and by name;
// which character of the simulation is theirs; where going back takes it;
// and where it is put.
struct Welcome {
    static constexpr std::string_view kName = "welcome";
    Seat seat = 0;
    std::uint64_t number = 0;
    std::string name;
    Entity character = 0;
    world::Position start;
    world::Position feet;
};

// A player has not joined, and why, in a word: someone is playing that
// character already (kPlaying); what a new one was to be called is no name
// a character can have (kNoName), or is another's on this host (kNameTaken);
// or anything else, as that the seat has a player in it or has not said
// who they are. They may ask again.
struct Refused {
    static constexpr std::string_view kName = "refused";
    Seat seat = 0;
    std::string why;

    static constexpr std::string_view kPlaying = "playing";
    static constexpr std::string_view kNoName = "name";
    static constexpr std::string_view kNameTaken = "taken";
};

// A site that a client is to show: one it comes near enough to see, one
// that is placed or changed where it can see, and one it had whose other
// form it is now to have. It is whole, for a client with a character near
// enough to go into it; or only what is seen of it from outside, as far as
// a site is seen at all. And a site it is to show no longer, taken out of
// the world or gone too far off. A client is told of the sites that its
// own players' characters are near, and of no others.
struct Placed {
    static constexpr std::string_view kName = "placed";
    world::PlacedSite site;
};
struct Unplaced {
    static constexpr std::string_view kName = "unplaced";
    std::uint32_t number = 0;
};

// Where a player's way through the world has got to: the site they are
// going to, if there is one, and how many they have been through. Told in
// a world as they join, and again whenever it changes.
struct Going {
    static constexpr std::string_view kName = "going";
    Seat seat = 0;
    std::optional<std::uint32_t> site;
    std::size_t done = 0;

    bool operator==(const Going&) const = default;
};

} // namespace game
