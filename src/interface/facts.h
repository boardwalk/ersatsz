#pragma once

#include "record/fields.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the client tells the interface's scripts each frame, of how things
// stand: Facts, and the things it is made of.
//
// Each says once what its fields are (record/fields.h). The scripts are
// given it as a table of those fields by name, a list as an array, and a
// field that holds nothing left out; and their Luau type for it, under the
// name kType gives, is written from the same (host_types). So a field put
// here is there for the scripts, with its type, and nowhere else says what
// it is.
namespace interface {

// A character there is to play: the number it is kept under and its name,
// how many sites it has been through, how many seconds it has been played,
// and whether someone is playing it now.
struct Character {
    static constexpr std::string_view kType = "Character";
    std::uint64_t number = 0;
    std::string name;
    std::uint64_t done = 0;
    std::uint64_t played = 0;
    bool playing = false;
};
template <typename Fields> void describe(Fields& fields, Character& character) {
    fields("number", character.number);
    fields("name", character.name);
    fields("done", character.done);
    fields("played", character.played);
    fields("playing", character.playing);
}

// A player who is saying who they are and choosing a character to join as:
// what they play with, or nothing if they have yet to touch anything; what
// they were told of what they last asked, if anything; which page they are
// at; whether what they asked is still being answered; the account they
// have said is theirs, once the host knows them; the name an account was
// last asked for by; the accounts remembered on this machine, by name; and
// their account's characters.
//
// The pages: "device", to press something on what they will play with, which
// is the game's to hear and not the interface's; "accounts", to choose one that is remembered;
// "login", to say a name and a password; "characters", to choose one of the account's; and "name",
// to say what a new one is called.
struct Joining {
    static constexpr std::string_view kType = "Joining";
    std::string device;
    std::string told;
    std::string page;
    bool busy = false;
    std::string account;
    std::string name;
    std::vector<std::string> accounts;
    std::vector<Character> characters;
};
template <typename Fields> void describe(Fields& fields, Joining& joining) {
    fields("device", joining.device);
    fields("told", joining.told);
    fields("page", joining.page);
    fields("busy", joining.busy);
    fields("account", joining.account);
    fields("name", joining.name);
    fields("accounts", joining.accounts);
    fields("characters", joining.characters);
}

// The menu the game begins with, while it is there: what it has to say of
// what was last asked, whether it is busy with it, and where a server was
// last connected to.
struct Menu {
    static constexpr std::string_view kType = "Menu";
    std::string told;
    bool busy = false;
    std::string address;
};
template <typename Fields> void describe(Fields& fields, Menu& menu) {
    fields("told", menu.told);
    fields("busy", menu.busy);
    fields("address", menu.address);
}

// How fast the game is going, over the last half second: frames a second;
// how long drawing a frame took, in milliseconds, and of that how long was
// spent waiting on the graphics card and on the screen; and how long a
// tick of the game takes.
struct Timing {
    static constexpr std::string_view kType = "Timing";
    double fps = 0.0;
    double drawing_ms = 0.0;
    double gpu_ms = 0.0;
    double screen_ms = 0.0;
    double tick_ms = 0.0;
};
template <typename Fields> void describe(Fields& fields, Timing& timing) {
    fields("fps", timing.fps);
    fields("drawing_ms", timing.drawing_ms);
    fields("gpu_ms", timing.gpu_ms);
    fields("screen_ms", timing.screen_ms);
    fields("tick_ms", timing.tick_ms);
}

// All the client says: the frame's number, which --frames takes to play a
// recording up to it; a few lines from the scene, where the character is
// and how the game is going; the menu, while the game is at it; a player
// who is joining, while one is; and how fast the game is going, once that
// has been measured.
struct Facts {
    static constexpr std::string_view kType = "Facts";
    std::uint64_t frame = 0;
    std::vector<std::string> status;
    std::optional<Menu> menu;
    std::optional<Joining> joining;
    bool may_add_player = false;
    std::optional<Timing> timing;
};
template <typename Fields> void describe(Fields& fields, Facts& facts) {
    fields("frame", facts.frame);
    fields("status", facts.status);
    fields("menu", facts.menu);
    fields("joining", facts.joining);
    fields("may_add_player", facts.may_add_player);
    fields("timing", facts.timing);
}

} // namespace interface
