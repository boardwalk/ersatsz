#pragma once

#include "record/fields.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The information that the client gives to the interface's scripts in each
// frame. The scripts get it as tables with the same field names. Their Luau
// types are generated from here, so new fields need nothing else.
namespace interface {

// `done` counts the places it has completed, and `played` is in seconds.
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

// A player who is logging in or choosing a character.
struct Joining {
    static constexpr std::string_view kType = "Joining";
    // Empty until the player has pressed something.
    std::string device;
    // A message for the player, if any.
    std::string told;
    // "device", "accounts", "login", "create", "characters" or "name".
    std::string page;
    // Waiting for the host.
    bool busy = false;
    // Empty until the player is logged in. `name` is the one that was last
    // tried, and `accounts` are the saved ones.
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

// The main menu. `address` is the last server.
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

struct Attribute {
    static constexpr std::string_view kType = "Attribute";
    std::string name;
    std::string value;
};
template <typename Fields> void describe(Fields& fields, Attribute& attribute) {
    fields("name", attribute.name);
    fields("value", attribute.value);
}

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

// `whose` is only set if several people play here. `before` is the kind of
// object in front of the character.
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

// `way` is "press", "tap" or "hold", or empty if it cannot be changed.
// `shared` lists other actions on this button. `needed` ones must stay.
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

// An action's bindings on one kind of device. `label` names them all, and
// `changed` means they are not the default.
struct DeviceBindings {
    static constexpr std::string_view kType = "DeviceBindings";
    std::string label;
    bool changed = false;
    std::vector<Bound> bound;
};
template <typename Fields> void describe(Fields& fields, DeviceBindings& bindings) {
    fields("label", bindings.label);
    fields("changed", bindings.changed);
    fields("bound", bindings.bound);
}

struct Control {
    static constexpr std::string_view kType = "Control";
    std::string layer;
    std::string name;
    std::string title;
    std::string help;
    DeviceBindings keyboard;
    DeviceBindings gamepad;
};
template <typename Fields> void describe(Fields& fields, Control& control) {
    fields("layer", control.layer);
    fields("name", control.name);
    fields("title", control.title);
    fields("help", control.help);
    fields("keyboard", control.keyboard);
    fields("gamepad", control.gamepad);
}

struct ControlGroup {
    static constexpr std::string_view kType = "ControlGroup";
    std::string name;
    std::string help;
    std::vector<Control> controls;
};
template <typename Fields> void describe(Fields& fields, ControlGroup& group) {
    fields("name", group.name);
    fields("help", group.help);
    fields("controls", group.controls);
}

// Waiting for the player to press a button to bind. `left` is in seconds.
struct Listening {
    static constexpr std::string_view kType = "Listening";
    std::string prompt;
    std::uint64_t left = 0;
};
template <typename Fields> void describe(Fields& fields, Listening& listening) {
    fields("prompt", listening.prompt);
    fields("left", listening.left);
}

// The controls screen. `device` is the kind that was used last, "keyboard" or
// "gamepad".
struct Controls {
    static constexpr std::string_view kType = "Controls";
    std::string device;
    std::string told;
    std::vector<ControlGroup> groups;
    std::optional<Listening> listening;
};
template <typename Fields> void describe(Fields& fields, Controls& controls) {
    fields("device", controls.device);
    fields("told", controls.told);
    fields("groups", controls.groups);
    fields("listening", controls.listening);
}

// Averages over half a second. `gpu_ms` and `screen_ms` are waiting times, and
// part of `drawing_ms`.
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

// A player here who is in the world. `character` is an id for `get_object`. The
// rest is their part of the window, which is 1 wide and 1 high.
struct LocalPlayer {
    static constexpr std::string_view kType = "LocalPlayer";
    std::uint64_t character = 0;
    double left = 0.0;
    double top = 0.0;
    double width = 1.0;
    double height = 1.0;
    // False once their gamepad has gone. The next one that is used is theirs.
    bool has_device = true;
};
template <typename Fields> void describe(Fields& fields, LocalPlayer& player) {
    fields("character", player.character);
    fields("left", player.left);
    fields("top", player.top);
    fields("width", player.width);
    fields("height", player.height);
    fields("has_device", player.has_device);
}

// Optional parts are only there while they are being shown. `frame` is the
// number that --frames uses, and `seconds` the time since the last one.
struct Facts {
    static constexpr std::string_view kType = "Facts";
    std::uint64_t frame = 0;
    double seconds = 0.0;
    std::vector<std::string> status;
    std::vector<LocalPlayer> players;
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
    fields("seconds", facts.seconds);
    fields("status", facts.status);
    fields("players", facts.players);
    fields("menu", facts.menu);
    fields("joining", facts.joining);
    fields("inventory", facts.inventory);
    fields("may_add_player", facts.may_add_player);
    fields("may_leave", facts.may_leave);
    fields("controls", facts.controls);
    fields("timing", facts.timing);
}

} // namespace interface
