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

// To play alone; to leave the game.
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

// For another player to join on this screen, who then says with which
// device, and who they are (interface::Joining).
struct AddPlayer {
    static constexpr std::string_view kWhat = "add_player";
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
template <typename Fields> void describe(Fields& fields, HostServer& asked) {
    fields("address", asked.address);
}
template <typename Fields> void describe(Fields& fields, Connect& asked) {
    fields("address", asked.address);
}
template <typename Fields> void describe(Fields& /*fields*/, Cancel& /*asked*/) {}
template <typename Fields> void describe(Fields& /*fields*/, AddPlayer& /*asked*/) {}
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

using Request = std::variant<Play, Quit, HostServer, Connect, Cancel, AddPlayer, LoginPage,
                             LoginSaved, Login, Join, NamePage, JoinNew, Back, StayOut>;

} // namespace interface
