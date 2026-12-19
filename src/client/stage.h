#pragma once

#include "render/renderer.h"
#include "render/scene.h"
#include "world/land.h"
#include "world/position.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace client {

// Something the client can run and show: a world, how it is drawn, and how
// the player's devices reach it. The client's main loop only knows this.
//
// Each frame, the stage is given the events that came, then ticked as many
// times as the clock says are due, then moved on to the frame and drawn.
// What happens in the game goes on in tick, and only there: it is the same
// on every machine. Everything that is only seen, the camera, things fading
// in and anything else that moves on screen without changing what happens,
// goes on in frame, by however long the frame was, as often as frames are
// drawn; and what moves in the game is drawn between its last two ticks.
class Stage {
public:
    Stage() = default;
    virtual ~Stage() = default;
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    // An event from the window or one of the player's devices.
    virtual void handle(const SDL_Event& event) = 0;

    // Advances the game by one tick.
    virtual void tick() = 0;

    // Moves what is only seen on by `seconds`, and has what moves in the game
    // drawn `between` of the way from where the tick before the last left it
    // to where the last did: 1 draws it as the last tick left it.
    virtual void frame(float /*seconds*/, float /*between*/) {}

    // What to draw now: a pane for each player's view, which between them
    // fill the picture.
    [[nodiscard]] virtual std::vector<render::Pane> panes() const = 0;

    // A player who is saying who they are and choosing a character to join
    // as, if one is, for the interface to show: what they play with; what
    // they were told of what they last asked, if anything; which page of it
    // they are at, and whether something asked is still being answered; the
    // account they have said is theirs, once the host knows them; the name
    // an account was last asked for by; the accounts remembered on this
    // machine, by name; and that account's characters, a line each of four
    // numbers and a name: the character's number, the sites it has been
    // through, the seconds it has been played, 1 if someone is playing it
    // now, and what it is called.
    //
    // The pages: accounts, to choose one that is remembered; login, to say
    // a name and a password; characters, to choose one of the account's;
    // and name, to say what a new one is called.
    struct Joining {
        std::string device;
        std::string told;
        std::string page;
        bool busy = false;
        std::string account;
        std::string name;
        std::vector<std::string> accounts;
        std::vector<std::string> characters;
    };
    [[nodiscard]] virtual std::optional<Joining> joining() const {
        return std::nullopt;
    }

    // Whether the interface may have an event before the stage does: not,
    // while a player is choosing, one from any device but theirs, so that
    // the others play on; but the keyboard's while there is something to
    // type, whoever is choosing.
    [[nodiscard]] virtual bool interface_may_take(const SDL_Event& /*event*/) const {
        return true;
    }

    // Something the interface asks for: `what`, with a number and some
    // words. A stage takes no notice of what it does not know.
    //
    // What the player who is choosing asks:
    //
    //   login_page          to say a name and a password
    //   login_saved, words  to be the account of that name that is
    //                       remembered here
    //   login_as, words     the name of their account
    //   login_with, words   its password, which goes no further than this
    //                       program
    //   login N             to be that account; and remembered here, if N
    //                       is not nought
    //   join N              to join as their account's character N
    //   name_page           to say what a new character is called
    //   join_new, words     to join as a new character of that name
    //   back                to go back a page
    //   stay_out            not to join after all
    virtual void request(std::string_view /*what*/, double /*value*/, std::string_view /*text*/) {}

    // Whether the stage is done with: there is something else to go on to,
    // or nothing. The client stops playing it.
    [[nodiscard]] virtual bool over() const {
        return false;
    }

    // The menu the stage is, if it is one, for the interface to show: what
    // it has to say of what was last asked, and whether it is busy with it;
    // and where a host was last joined.
    struct Menu {
        std::string told;
        bool busy = false;
        std::string address;
    };
    [[nodiscard]] virtual std::optional<Menu> menu() const {
        return std::nullopt;
    }

    // How things stand, a few words to a line, for the interface to show.
    [[nodiscard]] virtual std::vector<std::string> status() const = 0;

    // Shows how things are made, or stops: the edges of every triangle drawn
    // over the picture. A stage with nothing of the kind takes no notice.
    virtual void show_wires(bool /*shown*/) {}

    // Puts the camera where a picture is wanted from: turned `yaw` radians
    // round, `pitch` radians above the horizon, `distance` metres from what
    // it looks at. A stage whose camera does not go round something takes no
    // notice.
    virtual void look(float /*yaw*/, float /*pitch*/, float /*distance*/) {}
};

// How far off the host is made out to be, when it is: see remote::Lag.
// Each is in ticks but the share lost.
//
// All that goes between them goes as bytes, and the client makes the level
// itself from what the host says it is made from, with the map of the
// world read from `map` if it is made from one.
struct Away {
    int delay = 0;
    int jitter = 0;
    float loss = 0.0F;
    std::string map;
};

// Where on this machine a host is found by clients over the transport
// (src/net): on one of the machine's addresses, by name or as written, or
// on all of them if none is given; and on a port.
struct Listening {
    std::string address;
    std::uint16_t port = 0;
};

// How a stage's host, which is in this program, is reached other than
// straight: made out to be some way off, for the stage itself; and by
// others, over the transport, who then play in the same world. With
// others let in and `pace`, the stage keeps time by itself, a tick a
// sixtieth of a second, as it must with no window to keep it: those on
// other machines cannot follow a host that goes as fast as it can.
//
// `own` is the folder the player's own keys are kept in, by which those
// who join know the host for the same one: with none, keys are made for
// this once.
struct Reaching {
    std::optional<Away> away;
    std::optional<Listening> open;
    bool pace = false;
    std::optional<std::filesystem::path> own;
};

// Who the first player is, when that is said where the game was started
// and not asked in its window: the name of their account; something that
// gives its password, wanted only if what was kept of it is not remembered
// on this machine; and what their character is called, which is the first
// their account has if it is not said, or a new one called as the account
// is.
struct First {
    std::optional<std::string> login;
    std::function<std::optional<std::string>()> password;
    std::optional<std::string> character;
};

// What a stage on a host that keeps accounts goes by, beside the host: who
// the first player is, if that is said; whether there is anyone to ask who
// a player is, which there is with a window; and whether a recording is
// being played, in which nothing is proved and nothing remembered.
struct Who {
    First first;
    bool asks = true;
    bool replayed = false;
};

// The first dungeon, with a character to run and jump around it. With `bot`,
// a bot plays instead of the player's devices.
//
// `how`, here and for the stages after it, is how the host is reached.
// Made out to be some way off, it is still in this program, but the stage
// reaches it as it would one on another machine, with that much between
// them, and draws from a simulation of its own that looks ahead of the
// host's (remote/ahead.h).
std::unique_ptr<Stage> make_dungeon_stage(render::Renderer& renderer, bool bot,
                                          const Reaching& how = {});

// A dungeon made by rule from a seed (world/made_dungeon.h), the same way,
// in an envelope of so many columns eastwards, floors, and columns
// southwards. Nothing if that is too small for a dungeon, or too high.
std::unique_ptr<Stage> make_made_stage(render::Renderer& renderer, std::uint64_t seed,
                                       world::Cell shape, bool bot, const Reaching& how = {});

// A made-up stretch of land, with a character to run and jump around it. Its
// ground is blocks world::kLandBlock cells on a side, and it is drawn in
// `levels` sizes of block, each reaching twice as far as the one before. The ground follows
// the character and the camera; `steady` has the drawing of it keep exactly
// in step, at the cost of a pause now and then, so that the same frame always
// shows the same thing.
std::unique_ptr<Stage> make_land_stage(render::Renderer& renderer, int levels, bool steady,
                                       const Reaching& how = {});

// How the world scene is set up.
struct WorldSetup {
    // Who plays.
    Who who;
    // The map the land is made from.
    std::string map;
    // The folder what has been placed in the world and the players are kept
    // in, if they are kept.
    std::optional<std::filesystem::path> keep;
    // How the host is reached.
    Reaching how;
    // How the land is drawn: see make_land_stage.
    int levels = world::kLandLevels;
    // Where a character comes into the world if it is new and that is
    // asked for.
    std::optional<world::Cell> start;
    // Whether the land is made level everywhere, 100 m above the sea, and
    // not as the map makes it; whether its drawing keeps in step, as
    // make_land_stage has it; and whether a bot plays.
    bool level = true;
    bool steady = false;
    bool bot = false;
};

// A host on another machine, or run by another program on this one, found
// over the transport: where it is, by name or address as written, and its
// port; where the map of the world is read from, for a level made from
// it; who plays; and whether the stage is to keep time by itself, a tick a
// sixtieth of a second, as it must with no window to keep it.
//
// `own` is the folder the player's own keys are kept in, by which the host
// knows the machine for the same one each time, and where the keys of the
// hosts met are remembered: a host met before that has another key now is
// not joined. With none, keys are made for this once and any host is
// taken for itself.
struct JoinSetup {
    std::string host;
    std::uint16_t port = 0;
    std::string map;
    Who who;
    bool steady = false;
    bool pace = false;
    std::optional<std::filesystem::path> own;
};

// The stage of a client of such a host: whatever level the host has, as the
// host tells it. Nothing, having said why, if the host is not found or
// does not let the player in.
std::unique_ptr<Stage> make_joined_stage(render::Renderer& renderer, const JoinSetup& setup);

// Where a host is found by clients, from how it is written: a port, or an
// address and a port with a colon between. Nothing if the port is not a
// port.
[[nodiscard]] std::optional<Listening> listening_of(std::string_view written);
// Puts where a host is to be joined, from how it is written, into how it is
// joined: a machine, and a port after a colon if it is not `usual`.
void join_at(std::string_view written, std::uint16_t usual, JoinSetup& setup);

// The menu the game begins with: nothing is played on it. It is a stage so
// that the client runs it and the interface shows it like any other; what
// its player asks for comes as the interface's requests:
//
//   play              to play alone
//   host, words       to play and let others join, where the words say: a
//                     port, or an address and a port
//   join, words       to join the host where the words say, as --join
//                     takes it: it is found while the menu goes on being
//                     drawn
//   cancel            not to, after all
//   quit              to leave
//
// It is over once something has been chosen that can be gone on to. Who
// plays is asked after it, by the stage gone on to.
class MenuStage : public Stage {
public:
    enum class Chose : std::uint8_t { Nothing, Play, Host, Join, Quit };
    [[nodiscard]] virtual Chose chose() const = 0;
    // Where others are to find the game, if hosting was chosen.
    [[nodiscard]] virtual Listening where() const = 0;
    // The stage of the host that was joined, if joining was chosen.
    [[nodiscard]] virtual std::unique_ptr<Stage> take_joined() = 0;
    // What was chosen came to nothing: the menu is back, and says why.
    virtual void came_to_nothing(std::string why) = 0;
};

// `join` is how a host is joined, all but where it is, which the menu asks
// for; where a host was last joined is kept in its folder of the player's
// own, to be offered again.
std::unique_ptr<MenuStage> make_menu_stage(render::Renderer& renderer, const JoinSetup& join);

// The game: the land of a map, with what has been placed in it, and a
// player with their way through it. What has been placed and the players'
// characters are read from where they are kept, if they are; a new one comes in at
// `start`, or if that is nothing the first at a place chosen on the world
// that is kept in assets and every other somewhere chosen by chance.
// Whenever the player goes into the dungeon of the site they are going to,
// the next is placed, and the world is kept. With `bot`, a bot walks the
// way. Nothing if there is no map, or what is kept cannot be read.
std::unique_ptr<Stage> make_world_stage(render::Renderer& renderer, const WorldSetup& setup);

// The physics test scene from src/tumble.
std::unique_ptr<Stage> make_tumble_stage(render::Renderer& renderer);

} // namespace client
