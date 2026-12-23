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

// Something an object carries, by name, in words.
struct Attribute {
    static constexpr std::string_view kType = "Attribute";
    std::string name;
    std::string value;
};
template <typename Fields> void describe(Fields& fields, Attribute& attribute) {
    fields("name", attribute.name);
    fields("value", attribute.value);
}

// An object a character holds: its id, by which it is asked for, its kind,
// and all it carries.
struct HeldObject {
    static constexpr std::string_view kType = "HeldObject";
    std::uint64_t id = 0;
    std::string kind;
    std::vector<Attribute> carrying;
};
template <typename Fields> void describe(Fields& fields, HeldObject& object) {
    fields("id", object.id);
    fields("kind", object.kind);
    fields("carrying", object.carrying);
}

// What a player's character holds, while the player is looking at that: whose
// it is, where more than one play here; the kind of what is before the
// character, which an object would be used on, if anything is; and the
// objects.
struct Inventory {
    static constexpr std::string_view kType = "Inventory";
    std::string whose;
    std::string before;
    std::vector<HeldObject> objects;
};
template <typename Fields> void describe(Fields& fields, Inventory& inventory) {
    fields("whose", inventory.whose);
    fields("before", inventory.before);
    fields("objects", inventory.objects);
}

// Something a player can do: the layer it is in and its name, by which it is
// asked for, and what it is called; what does it on the device shown, in
// words; whether that is not what it is by default; and whether something it
// is bound to does something else as well.
struct Control {
    static constexpr std::string_view kType = "Control";
    std::string layer;
    std::string name;
    std::string title;
    std::string bound;
    bool changed = false;
    bool shared = false;
};
template <typename Fields> void describe(Fields& fields, Control& control) {
    fields("layer", control.layer);
    fields("name", control.name);
    fields("title", control.title);
    fields("bound", control.bound);
    fields("changed", control.changed);
    fields("shared", control.shared);
}

struct ControlGroup {
    static constexpr std::string_view kType = "ControlGroup";
    std::string name;
    std::vector<Control> controls;
};
template <typename Fields> void describe(Fields& fields, ControlGroup& group) {
    fields("name", group.name);
    fields("controls", group.controls);
}

// One of the things a control is bound to: in words; whether it is a "press",
// a "tap" or a "hold", or nothing if it can only be the one; what else it
// does, in words; and whether it has to stay bound to something.
struct Bound {
    static constexpr std::string_view kType = "Bound";
    std::string label;
    std::string way;
    std::string shared;
    bool needed = false;
};
template <typename Fields> void describe(Fields& fields, Bound& bound) {
    fields("label", bound.label);
    fields("way", bound.way);
    fields("shared", bound.shared);
    fields("needed", bound.needed);
}

// The control being changed: what it is called and does; what it is bound to
// on the device shown; whether that is not what it is by default; and while
// something is to be pressed to be bound, what to press, and how many more
// seconds that is waited for.
struct EditedControl {
    static constexpr std::string_view kType = "EditedControl";
    std::string title;
    std::string help;
    std::vector<Bound> bound;
    bool changed = false;
    std::string asked;
    std::uint64_t left = 0;
};
template <typename Fields> void describe(Fields& fields, EditedControl& edited) {
    fields("title", edited.title);
    fields("help", edited.help);
    fields("bound", edited.bound);
    fields("changed", edited.changed);
    fields("asked", edited.asked);
    fields("left", edited.left);
}

// Which button does what, while the player is looking at that: on the
// "keyboard", with the mouse, or on a "gamepad"; what they are told of what
// they last did, if anything; and the control being changed, if one is.
struct Controls {
    static constexpr std::string_view kType = "Controls";
    std::string device;
    std::string told;
    std::vector<ControlGroup> groups;
    std::optional<EditedControl> editing;
};
template <typename Fields> void describe(Fields& fields, Controls& controls) {
    fields("device", controls.device);
    fields("told", controls.told);
    fields("groups", controls.groups);
    fields("editing", controls.editing);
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
// who is joining, while one is; what a player's character holds, while they
// look at that; whether another may join; whether there is a
// menu to leave the game for; and how fast the game is going, once that has
// been measured.
struct Facts {
    static constexpr std::string_view kType = "Facts";
    std::uint64_t frame = 0;
    std::vector<std::string> status;
    std::optional<Menu> menu;
    std::optional<Joining> joining;
    std::optional<Inventory> inventory;
    bool may_add_player = false;
    bool may_leave = false;
    std::optional<Controls> controls;
    std::optional<Timing> timing;
};
template <typename Fields> void describe(Fields& fields, Facts& facts) {
    fields("frame", facts.frame);
    fields("status", facts.status);
    fields("menu", facts.menu);
    fields("joining", facts.joining);
    fields("inventory", facts.inventory);
    fields("may_add_player", facts.may_add_player);
    fields("may_leave", facts.may_leave);
    fields("controls", facts.controls);
    fields("timing", facts.timing);
}

} // namespace interface
