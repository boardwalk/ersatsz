#pragma once

#include "interface/objects.h"
#include "record/fields.h"
#include "sim/ids.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

// The requests that the interface's scripts can send to the game, with
// host.request({ what = NAME, ... }). `kWhat` is the name. The Luau types are
// generated from here. Screens ignore requests that are not for them.
namespace interface {

// ---- The main menu ----

struct Play {
    static constexpr std::string_view kWhat = "play";
};
struct Quit {
    static constexpr std::string_view kWhat = "quit";
};
// Play and let others join. The address is a port, or an address of this
// machine and a port.
struct HostServer {
    static constexpr std::string_view kWhat = "host_server";
    std::string address;
};
struct Connect {
    static constexpr std::string_view kWhat = "connect";
    std::string address;
};
// Stops connecting.
struct Cancel {
    static constexpr std::string_view kWhat = "cancel";
};

// ---- In the game ----

struct LeaveGame {
    static constexpr std::string_view kWhat = "leave_game";
};

struct AddPlayer {
    static constexpr std::string_view kWhat = "add_player";
};

// For the character's script, which reads it with sim:get_requests. It has no `kWhat`,
// because scripts send it with host.send_request.
struct CharacterRequest {
    sim::ObjectId character;
    std::string name;
    ObjectValues values;
};

// ---- The controls screen (interface::Controls) ----

struct ShowControls {
    static constexpr std::string_view kWhat = "show_controls";
};
struct CloseControls {
    static constexpr std::string_view kWhat = "close_controls";
};
// An action's bindings on one kind of device, "keyboard" or "gamepad".
struct ControlPlace {
    std::string layer;
    std::string name;
    std::string device;
};
// The next button that is pressed replaces binding number `which`, starting at
// 1. With 0 it is added.
struct Bind {
    static constexpr std::string_view kWhat = "bind";
    ControlPlace place;
    std::uint64_t which = 0;
};
struct StopBinding {
    static constexpr std::string_view kWhat = "stop_binding";
};
// `way` is "press", "tap" or "hold".
struct SetWay {
    static constexpr std::string_view kWhat = "set_way";
    ControlPlace place;
    std::uint64_t which = 0;
    std::string way;
};
struct Unbind {
    static constexpr std::string_view kWhat = "unbind";
    ControlPlace place;
    std::uint64_t which = 0;
};
struct ResetControl {
    static constexpr std::string_view kWhat = "reset_control";
    ControlPlace place;
};
// Resets all the bindings of one kind of device.
struct ResetControls {
    static constexpr std::string_view kWhat = "reset_controls";
    std::string device;
};
struct SwapSticks {
    static constexpr std::string_view kWhat = "swap_sticks";
};

// ---- Logging in and choosing a character (interface::Joining) ----

struct ShowLoginPage {
    static constexpr std::string_view kWhat = "show_login_page";
};
// Uses a login that is saved on this machine.
struct UseSavedLogin {
    static constexpr std::string_view kWhat = "use_saved_login";
    std::string name;
};
// The password never leaves this program.
struct LogIn {
    static constexpr std::string_view kWhat = "log_in";
    std::string name;
    std::string password;
    bool remember = false;
};
// Makes the account that was not there, with the password typed before.
struct CreateAccount {
    static constexpr std::string_view kWhat = "create_account";
};
// `character` is its number.
struct Join {
    static constexpr std::string_view kWhat = "join";
    std::uint64_t character = 0;
};
struct ShowNamePage {
    static constexpr std::string_view kWhat = "show_name_page";
};
// Makes a new character.
struct JoinNew {
    static constexpr std::string_view kWhat = "join_new";
    std::string name;
};
struct GoBack {
    static constexpr std::string_view kWhat = "go_back";
};
// Cancels joining.
struct StayOut {
    static constexpr std::string_view kWhat = "stay_out";
};

template <typename Fields> void describe(Fields& fields, HostServer& asked) {
    fields("address", asked.address);
}
template <typename Fields> void describe(Fields& fields, Connect& asked) {
    fields("address", asked.address);
}
template <typename Fields> void describe(Fields& fields, UseSavedLogin& asked) {
    fields("name", asked.name);
}
template <typename Fields> void describe(Fields& fields, LogIn& asked) {
    fields("name", asked.name);
    fields("password", asked.password);
    fields("remember", asked.remember);
}
template <typename Fields> void describe(Fields& fields, Join& asked) {
    fields("character", asked.character);
}
template <typename Fields> void describe(Fields& fields, JoinNew& asked) {
    fields("name", asked.name);
}
template <typename Fields> void describe(Fields& fields, ControlPlace& place) {
    fields("layer", place.layer);
    fields("name", place.name);
    fields("device", place.device);
}
template <typename Fields> void describe(Fields& fields, Bind& asked) {
    describe(fields, asked.place);
    fields("which", asked.which);
}
template <typename Fields> void describe(Fields& fields, SetWay& asked) {
    describe(fields, asked.place);
    fields("which", asked.which);
    fields("way", asked.way);
}
template <typename Fields> void describe(Fields& fields, Unbind& asked) {
    describe(fields, asked.place);
    fields("which", asked.which);
}
template <typename Fields> void describe(Fields& fields, ResetControl& asked) {
    describe(fields, asked.place);
}
template <typename Fields> void describe(Fields& fields, ResetControls& asked) {
    fields("device", asked.device);
}
using Request =
    std::variant<Play, Quit, LeaveGame, HostServer, Connect, Cancel, AddPlayer, ShowLoginPage,
                 UseSavedLogin, LogIn, CreateAccount, Join, ShowNamePage, JoinNew, GoBack, StayOut,
                 ShowControls, CloseControls, Bind, StopBinding, SetWay, Unbind, ResetControl,
                 ResetControls, SwapSticks, CharacterRequest>;

} // namespace interface
