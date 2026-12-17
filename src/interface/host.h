#pragma once

#include "render/scene.h"
#include "text/fonts.h"
#include "text/layout.h"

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
// stand (Facts, as a table of them by name) and the size of the picture in
// pixels, and draws what it shows by calling the host:
//
//     local host = require("host")
//     host.fill(left, top, right, bottom, color)  a rectangle in one colour
//     host.text(x, baseline, words, size, color)  a line of text, its baseline
//                                                 put on a whole pixel; gives
//                                                 back how wide it is
//     host.measure(words, size)                   how wide a line would be
//     host.metrics(size)                          how far the face's letters
//                                                 reach above the baseline and
//                                                 below it, and the gap it
//                                                 leaves between lines
//
// Sizes are pixels to the em; places are pixels from the picture's top left,
// and need not be whole. A colour is {r, g, b, a}, each from 0 to 1, the
// colour as it is picked, gamma-encoded, as on the web; a is how much it
// covers, 1 if it is left out. What is drawn later is drawn over what was
// drawn before.
//
// require(NAME) runs the folder's NAME.luau once and gives back what it gave
// back, as Luau's require does; require("host") gives the host. Every script
// runs in a sandbox: the libraries cannot be changed, and each script's
// globals are its own. The libraries are Luau's, without the ones that reach
// outside: there is no reading or writing of files.
//
// When any script in the folder changes, the scripts are started again from
// the entry, with nothing kept. A script that cannot be run, that fails, or
// that runs too long is reported, once until the report changes, and drawn
// on the picture instead of the interface until it is put right.
namespace interface {

// What the client tells the interface, by name: a number, a line of text, or
// several lines.
struct Fact {
    std::string name;
    std::variant<double, std::string, std::vector<std::string>> value;
};
using Facts = std::vector<Fact>;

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

    // Has the scripts draw a frame of the interface, `width` by `height`
    // pixels, over what is in `overlay`; or, if they cannot, says why there.
    void frame(const Facts& facts, float width, float height, std::vector<render::Quad>& overlay);

    // Why the scripts cannot draw, or nothing if they can.
    [[nodiscard]] const std::string& error() const;

private:
    struct Running;
    std::unique_ptr<Running> running_;
};

// Adds a line of text, laid out by text::lay_out, to an overlay in `color`.
void add_text(const text::Line& line, render::Rgba color, std::vector<render::Quad>& overlay);

// A colour as it is picked, gamma-encoded, from 0 to 1, in linear light.
float linear(float encoded);

} // namespace interface
