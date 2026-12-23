#pragma once

#include "record/fields.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

// What the interface's scripts ask of the game: Request, one of the things
// here.
//
// A script asks with a table that says which by its name, and gives what
// goes with it by name:
//
//     host.request({ what = "login", name = name, password = password, remember = true })
//
// Each says once what its name is (kWhat) and what goes with it
// (record/fields.h); the scripts' Luau type for what may be asked is
// written from the same (host_types), so a name there is none of, or
// something missing or of the wrong kind, is found when they are checked.
// Whichever stage is being played takes what is asked, and takes no notice
// of what it does not answer to.
namespace interface {

// ---- Asked of the menu the game begins with ----

// To play alone; and to leave the program, asked of a game being played
// too.
struct Play {
    static constexpr std::string_view kWhat = "play";
};
struct Quit {
    static constexpr std::string_view kWhat = "quit";
};
// To play and let others in, where `address` says: a port, or an address
// of this machine and a port.
struct HostServer {
    static constexpr std::string_view kWhat = "host";
    std::string address;
};
// To play on the server at `address`, which is looked for while the menu
// goes on being drawn; and not to, after all.
struct Connect {
    static constexpr std::string_view kWhat = "connect";
    std::string address;
};
struct Cancel {
    static constexpr std::string_view kWhat = "cancel";
};

// ---- Asked while the game is played ----

// To leave this game, or the server it is on, for the menu the game begins
// with (Facts::may_leave).
struct MainMenu {
    static constexpr std::string_view kWhat = "main_menu";
};

// For another player to join on this screen, who then says with which
// device, and who they are (interface::Joining).
struct AddPlayer {
    static constexpr std::string_view kWhat = "add_player";
};

// ---- Asked to change what the buttons do (interface::Controls) ----

// To see and change which button does what; and to have done with it.
struct ShowControls {
    static constexpr std::string_view kWhat = "show_controls";
};
struct CloseControls {
    static constexpr std::string_view kWhat = "close_controls";
};
// To see what is bound on "keyboard", which has the mouse with it, or on
// "gamepad".
struct ControlsDevice {
    static constexpr std::string_view kWhat = "controls_device";
    std::string device;
};
// To change one of them; and to have done with that one.
struct EditControl {
    static constexpr std::string_view kWhat = "edit_control";
    std::string layer;
    std::string name;
};
struct DoneControl {
    static constexpr std::string_view kWhat = "done_control";
};
// For what is pressed next to be bound to it, in place of the one of that
// number, from 1, or as one more with 0; and not to, after all.
struct Bind {
    static constexpr std::string_view kWhat = "bind";
    std::uint64_t which = 0;
};
struct StopBinding {
    static constexpr std::string_view kWhat = "stop_binding";
};
// For the one of that number to be done by a "press", a "tap" or a "hold";
// and for it to go.
struct SetWay {
    static constexpr std::string_view kWhat = "set_way";
    std::uint64_t which = 0;
    std::string way;
};
struct Unbind {
    static constexpr std::string_view kWhat = "unbind";
    std::uint64_t which = 0;
};
// For the one being changed, or everything, to be as it is by default on
// the device shown.
struct ResetControl {
    static constexpr std::string_view kWhat = "reset_control";
};
struct ResetControls {
    static constexpr std::string_view kWhat = "reset_controls";
};
// For each of a gamepad's sticks to do what the other does.
struct SwapSticks {
    static constexpr std::string_view kWhat = "swap_sticks";
};

// ---- Asked by a player who is looking at what their character holds
// (interface::Inventory) ----

// To use one of the objects: on what is before the character, if anything
// is, or by itself. To put one down. And to look no more.
struct UseObject {
    static constexpr std::string_view kWhat = "use_object";
    std::uint64_t id = 0;
};
struct DropObject {
    static constexpr std::string_view kWhat = "drop_object";
    std::uint64_t id = 0;
};
struct CloseInventory {
    static constexpr std::string_view kWhat = "close_inventory";
};

// ---- Asked by a player who is saying who they are and choosing a
// character (interface::Joining) ----

// To turn to the page where a name and a password are said.
struct LoginPage {
    static constexpr std::string_view kWhat = "login_page";
};
// To be the account of that name that is remembered on this machine.
struct LoginSaved {
    static constexpr std::string_view kWhat = "login_saved";
    std::string name;
};
// To be the account of that name, whose password this is; and remembered
// on this machine, if so. The password goes no further than this program.
struct Login {
    static constexpr std::string_view kWhat = "login";
    std::string name;
    std::string password;
    bool remember = false;
};
// To join as the character of their account that is kept under a number.
struct Join {
    static constexpr std::string_view kWhat = "join";
    std::uint64_t character = 0;
};
// To turn to the page where a new character is named; and to join as a
// new character of that name.
struct NamePage {
    static constexpr std::string_view kWhat = "name_page";
};
struct JoinNew {
    static constexpr std::string_view kWhat = "join_new";
    std::string name;
};
// To go back a page; and not to join after all.
struct Back {
    static constexpr std::string_view kWhat = "back";
};
struct StayOut {
    static constexpr std::string_view kWhat = "stay_out";
};

template <typename Fields> void describe(Fields& /*fields*/, Play& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, Quit& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, MainMenu& /*asked*/) {}
template <typename Fields> void describe(Fields& fields, HostServer& asked) {
    fields("address", asked.address);
}
template <typename Fields> void describe(Fields& fields, Connect& asked) {
    fields("address", asked.address);
}
template <typename Fields> void describe(Fields& /*fields*/, Cancel& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, AddPlayer& /*asked*/) {}
template <typename Fields> void describe(Fields& fields, UseObject& asked) {
    fields("id", asked.id);
}
template <typename Fields> void describe(Fields& fields, DropObject& asked) {
    fields("id", asked.id);
}
template <typename Fields> void describe(Fields& /*fields*/, CloseInventory& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, LoginPage& /*asked*/) {}
template <typename Fields> void describe(Fields& fields, LoginSaved& asked) {
    fields("name", asked.name);
}
template <typename Fields> void describe(Fields& fields, Login& asked) {
    fields("name", asked.name);
    fields("password", asked.password);
    fields("remember", asked.remember);
}
template <typename Fields> void describe(Fields& fields, Join& asked) {
    fields("character", asked.character);
}
template <typename Fields> void describe(Fields& /*fields*/, NamePage& /*asked*/) {}
template <typename Fields> void describe(Fields& fields, JoinNew& asked) {
    fields("name", asked.name);
}
template <typename Fields> void describe(Fields& /*fields*/, Back& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, StayOut& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, ShowControls& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, CloseControls& /*asked*/) {}
template <typename Fields> void describe(Fields& fields, ControlsDevice& asked) {
    fields("device", asked.device);
}
template <typename Fields> void describe(Fields& fields, EditControl& asked) {
    fields("layer", asked.layer);
    fields("name", asked.name);
}
template <typename Fields> void describe(Fields& /*fields*/, DoneControl& /*asked*/) {}
template <typename Fields> void describe(Fields& fields, Bind& asked) {
    fields("which", asked.which);
}
template <typename Fields> void describe(Fields& /*fields*/, StopBinding& /*asked*/) {}
template <typename Fields> void describe(Fields& fields, SetWay& asked) {
    fields("which", asked.which);
    fields("way", asked.way);
}
template <typename Fields> void describe(Fields& fields, Unbind& asked) {
    fields("which", asked.which);
}
template <typename Fields> void describe(Fields& /*fields*/, ResetControl& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, ResetControls& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, SwapSticks& /*asked*/) {}

using Request = std::variant<Play, Quit, MainMenu, HostServer, Connect, Cancel, AddPlayer,
                             LoginPage, LoginSaved, Login, Join, NamePage, JoinNew, Back, StayOut,
                             ShowControls, CloseControls, ControlsDevice, EditControl, DoneControl,
                             Bind, StopBinding, SetWay, Unbind, ResetControl, ResetControls,
                             SwapSticks, UseObject, DropObject, CloseInventory>;

} // namespace interface
