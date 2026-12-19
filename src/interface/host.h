#pragma once

#include "render/scene.h"
#include "text/fonts.h"
#include "text/layout.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// The interface: what is drawn flat over the picture of the world, made each
// frame by Luau scripts.
//
// The scripts are files in one folder, NAME.luau each. The host starts from
// one of them, the entry, which gives back a table with a function in it:
//
//     return {
//         frame = function(facts, width, height) ... end,
//     }
//
// frame is called once a frame drawn, with what the client says of how things
// stand (Facts, as a table of them by name: see kFacts) and the size of the
// picture, and
// draws what it shows by calling the host:
//
//     local host = require("@host")
//     host.fill(left, top, right, bottom, color)  a rectangle in one colour
//     host.text(x, baseline, words, size, color, effects)
//                                                 a line of text, its baseline
//                                                 put on a whole pixel; gives
//                                                 back how wide it is
//     host.measure(words, size)                   how wide a line would be
//     host.metrics(size)                          how far the face's letters
//                                                 reach above the baseline and
//                                                 below it, and the gap it
//                                                 leaves between lines
//     host.clip(left, top, right, bottom)         cuts what is drawn from now
//                                                 on to a box, within the box
//                                                 cut to before, until
//     host.unclip()                               puts back the box before
//     host.text_input(wanted)                     whether the scripts want
//                                                 text typed: see Event
//     host.request(what, value, words)            asks the game for something,
//                                                 by name, with a number and
//                                                 some words if it takes
//                                                 them: see Request
//
// The scripts measure in points, each `scale` of the picture's pixels (see
// Host::frame), from the picture's top left; text sizes are points to the
// em. Places need not be whole: a rectangle's edges are put on the nearest
// pixels, and a line's baseline on a whole pixel. A colour is {r, g, b, a}, each from 0 to 1, the
// colour as it is picked, gamma-encoded, as on the web; a is how much it
// covers, 1 if it is left out. What is drawn later is drawn over what was
// drawn before.
//
// Text may be drawn with effects under it, each with its colour and its
// sizes in points; any left out is not drawn, and any size left out is as
// here:
//
//     { outline = { color = { 0, 0, 0 }, width = 1 },
//       shadow = { color = { 0, 0, 0, 0.6 }, x = 1, y = 1, softness = 0 },
//       glow = { color = { 1, 0.8, 0.3 }, width = 4 } }
//
// an outline round each letter; a shadow of the outlined letters, moved by
// x and y, its edge `softness` softer; and a glow round them, fading out over
// `width`. Each reaches only as far as the fields the text is drawn from do,
// a quarter of an em for text smaller than 40 pixels to the em and an
// eighth for larger (text/field.h), and is kept within that.
//
// require("./NAME") runs the folder's NAME.luau once and gives back what it
// gave back, as Luau's require does; require("@host") gives the host, and
// require("@settings") the client's settings (interface/settings_script.h).
// These are the paths of Luau's own require, so Luau's type checker and
// editors find the same scripts (src/luaucheck). Every script runs in a
// sandbox: the libraries cannot be changed, and each script's globals are its
// own. The libraries are Luau's, without the ones that reach outside: there
// is no reading or writing of files.
//
// What the host gives, and what it is given, have Luau types, which
// host_types() writes out.
//
// An entry may also give an event function, called with each event from the
// player's devices before the game sees it (Event, as a table), which gives
// back true if the interface takes it: see Host::event.
//
// When any script in the folder changes, the scripts are started again from
// the entry, with nothing kept. A script that cannot be run, that fails, or
// that runs too long is reported, once until the report changes, and drawn
// on the picture instead of the interface until it is put right.
namespace interface {

// What the client tells the interface, by name: a number or some lines.
struct Fact {
    std::string name;
    std::variant<double, std::vector<std::string>> value;
};
using Facts = std::vector<Fact>;

// The facts the client gives: each one's name, what it is, whether it is
// always there, and what it says. The host refuses a fact that is not one of
// these or not of its kind, and a frame without one that is always there;
// the scripts' type for them (Facts, in host_types) is written from these.
struct FactKind {
    enum class Of : std::uint8_t { Number, Lines };
    std::string_view name;
    Of of;
    bool always;
    std::string_view about;
};
inline constexpr std::array kFacts{
    FactKind{
        .name = "frame",
        .of = FactKind::Of::Number,
        .always = true,
        .about = "the frame's number, which --frames takes to play a recording up to it",
    },
    FactKind{
        .name = "status",
        .of = FactKind::Of::Lines,
        .always = true,
        .about = "a few lines from the scene: where the character is, and how the game is going",
    },
    FactKind{
        .name = "menu",
        .of = FactKind::Of::Lines,
        .always = false,
        .about = "while the game is at its menu: what the menu has to say of what was last asked, "
                 "1 if it is busy with it, and where a host was last joined",
    },
    FactKind{
        .name = "joining",
        .of = FactKind::Of::Lines,
        .always = false,
        .about = "while a player is saying who they are and choosing a character to join as: "
                 "what they play with, if that is known; what they were told of what they last "
                 "asked; the page they are at, accounts, login, characters or name; 1 if the "
                 "game is busy with what they asked; the account they are, once known; and the "
                 "name an account was last asked for by",
    },
    FactKind{
        .name = "accounts",
        .of = FactKind::Of::Lines,
        .always = false,
        .about = "the accounts remembered on this machine that they may choose from, by name",
    },
    FactKind{
        .name = "characters",
        .of = FactKind::Of::Lines,
        .always = false,
        .about = "their account's characters, a line each of four numbers and a name: the "
                 "character's number, the sites it has been through, the seconds it has been "
                 "played, 1 if someone is playing it now, and what it is called",
    },
    FactKind{
        .name = "fps",
        .of = FactKind::Of::Number,
        .always = false,
        .about = "frames a second, over the last half second; it and the times below come "
                 "after that",
    },
    FactKind{
        .name = "drawing_ms",
        .of = FactKind::Of::Number,
        .always = false,
        .about = "how long drawing a frame took, of which these two",
    },
    FactKind{
        .name = "gpu_ms",
        .of = FactKind::Of::Number,
        .always = false,
        .about = "waiting on the graphics card",
    },
    FactKind{
        .name = "screen_ms",
        .of = FactKind::Of::Number,
        .always = false,
        .about = "waiting on the screen",
    },
    FactKind{
        .name = "tick_ms",
        .of = FactKind::Of::Number,
        .always = false,
        .about = "how long a tick of the game takes",
    },
};

// Something the scripts ask of the game: what, by a name the game knows,
// with a number to go with it, nought if it needs none, and some words,
// none if it needs none. It is the one way the
// interface acts on the game, and the client gives it to the game as it
// gives it the players' devices: so a recording has it, and what was done
// through the interface happens again when the recording is played.
struct Request {
    std::string what;
    double value = 0.0;
    std::string text;
};

// An event from the player's devices, as the interface is given it. `kind`
// is one of
//   mouse_move               x, y: where the mouse now is, in points
//   mouse_down, mouse_up     name: "left", "middle", "right", "x1" or "x2";
//                            x, y
//   wheel                    x, y: notches across and away from the player
//   key_down, key_up         name: the key, as SDL names it, in lower case
//                            with '_' for ' ': "a", "return", "left_shift";
//                            repeated: when a held key repeats; shift, ctrl,
//                            alt: whether they were held
//   pad_down, pad_up         name: the gamepad's button by where it is:
//                            "south", "east", "west", "north", "dpad_up",
//                            "dpad_down", "dpad_left", "dpad_right", "start",
//                            "back", "left_shoulder", "right_shoulder", ...
//   pad_axis                 name: "left_x", "left_y", "right_x", "right_y",
//                            "left_trigger" or "right_trigger"; value: -1 to
//                            1, down and right positive, a trigger 0 to 1
//   text                     text: what was typed, as UTF-8, only while the
//                            scripts want text (host.text_input)
// The scripts are given only the fields of the event's kind, each a type of
// its own (MouseMove, KeyDown, ...: see host_types).
struct Event {
    std::string kind;
    std::string name;
    std::string text;
    float x = 0.0F;
    float y = 0.0F;
    float value = 0.0F;
    bool repeated = false;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
};

class Host {
public:
    // Starts the scripts in `folder` from `entry`.luau, to draw text in `face`.
    Host(std::filesystem::path folder, std::string entry, text::Fonts& fonts, text::FaceId face);
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    Host(Host&&) = delete;
    Host& operator=(Host&&) = delete;

    // Starts the scripts again if any has changed since they were started.
    // Cheap enough to call every frame: it looks at most twice a second.
    void poll();

    // The same, looking now.
    void look();

    // Has the scripts draw a frame of the interface over a picture `width` by
    // `height` pixels, a point to the scripts being `scale` of them, over
    // what is in `overlay`; or, if they cannot, says why there.
    void frame(const Facts& facts, float width, float height, float scale,
               std::vector<render::Quad>& overlay);

    // Gives the entry's event function an event: true if the interface takes
    // it, and false if the game should have it, as it should when the entry
    // has no event function, or the scripts fail.
    bool event(const Event& event);

    // Whether the scripts want text typed, which the client should ask its
    // window for.
    [[nodiscard]] bool wants_text() const;

    // What the scripts have asked of the game since this was last called,
    // in order.
    [[nodiscard]] std::vector<Request> take_requests();

    // Why the scripts cannot draw, or nothing if they can.
    [[nodiscard]] const std::string& error() const;

private:
    struct Running;
    std::unique_ptr<Running> running_;

    friend std::string host_types();
};

// The Luau types of what require("@host") gives, and of what the host gives
// the scripts and asks of them (an entry, the facts, the events), as a Luau
// module: what the type checker and editors are given for "@host".
std::string host_types();

// Adds a line of text, laid out by text::lay_out, to an overlay in `color`.
void add_text(const text::Line& line, render::Rgba color, std::vector<render::Quad>& overlay);

// A colour as it is picked, gamma-encoded, from 0 to 1, in linear light.
float linear(float encoded);

} // namespace interface
