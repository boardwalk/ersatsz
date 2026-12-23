// The game as a player runs it: a window, input, and a world ticking at a
// fixed rate.
//
//   ersatsz [--scene NAME[:SEED]] [--frames N] [--screenshot FILE.png]
//           [--headless] [--size WxH] [--validate]
//
//   --scene NAME    what to run: world (the default), the game, its land
//                   made from the map of the world in assets/world.map,
//                   looked for beside the game (assets/assets.h); or, left over
//                   from building it, dungeon, one dungeon; made, a dungeon
//                   made by rule, from seed 1 unless given as made:SEED;
//                   or land, a made-up stretch of ground to try its shapes on
//   --bot           let a bot play the dungeon, or the one made
//   --map-land      in the world scene, the land as the map makes it, hills,
//                   cliffs and sea, and not level everywhere, as it is unless
//                   asked: the land is for the game to be put on, and is
//                   kept out of the game's way until it is made for it
//   --away D,J,L    have the host be as if it were some way off: what goes
//                   between it and the client takes D milliseconds each way
//                   and up to J more, by chance, and L in a hundred of what
//                   may be lost is. The host is still in this program; the
//                   client reaches it as it would one on another machine,
//                   and draws from a simulation of its own that looks ahead
//                   of the host's and goes back when it guessed wrong
//                   (remote/ahead.h). The readout says how far ahead it is
//   --serve WHERE   be a host with no window, which clients on other
//                   machines find and play in: the scene asked for, with
//                   nobody in it until someone joins. Until the program is
//                   told to stop. WHERE is a port (24642 is the usual one),
//                   on every address this machine has; or ADDRESS:PORT, on
//                   that one of them only, as 127.0.0.1:24642 lets in only
//                   what runs on this machine. Its world is the one that
//                   is played alone, unless --keep says otherwise
//   --open WHERE    play as usual, and let clients on other machines join,
//                   on a port or an address and a port as for --serve: they
//                   play in the same world
//   --join HOST     play in the world of a host on another machine, or in
//                   another program on this one, found at HOST, or at
//                   HOST:PORT if it is not on the usual port. Whatever
//                   the host's scene is. Nothing of the world is kept here;
//                   what is, in the folder --keep names or the game's own,
//                   is the machine's own keys (identity.key), by which the
//                   host knows it again, and the keys of the hosts it has
//                   met (hosts.txt): a host met before that has another
//                   key now is not joined
//   --login NAME    who the first player is, where the world is kept, here
//                   or on a host that is joined: everyone who plays in a
//                   world that is kept has an account, a name and a
//                   password, made the first time the host hears the name,
//                   and plays that account's characters and no others.
//                   With a window each player is asked who they are as
//                   they join, and may ask to be remembered on this
//                   machine: what the host is shown of the password is
//                   then kept with the machine's keys (logins.txt). The
//                   password itself never leaves the machine. This says it
//                   for the first without asking: with one who is
//                   remembered, that is enough; with no window, the
//                   password is a line of what the program is given to
//                   read
//   --character NAME  with --login, the character the first player plays:
//                   one of their account's, or a new one of that name. The
//                   first their account has unless told otherwise, or a new
//                   one called as the account is
//   --keep DIR      keep what is placed in the world, and the players, in
//                   the folder DIR: the game's own folder for the user
//                   unless told otherwise, and nowhere with --headless.
//                   --keep - keeps nothing. A world is open in one program
//                   at a time: another that would open it is refused
//   --settings FILE the client's own tuning, read from FILE while the game
//                   runs (src/settings/settings.h): settings.luau in the
//                   game's own folder for the user unless told otherwise, and
//                   none with --headless. --settings - leaves every setting
//                   at its default
//   --bindings FILE which button does what, read from FILE while the game
//                   runs (src/bindings/bindings.h): bindings.luau, found or
//                   not as the settings are. --bindings - leaves everything
//                   as it is bound by default
//   --replay FILE   play a recording again (see below): nothing else says
//                   what is played. With --headless, as fast as it can, and
//                   with the settings a window would have
//   --record FILE   record the session to FILE, with a window or without
//   --log FILE      write the log to FILE (see below). --log - writes it to
//                   the terminal
//   --frames N      exit after N frames
//   --screenshot F  save the last frame as a PNG
//   --headless      no window: one tick for every frame, so the same frame
//                   number always shows the same thing, and only the last
//                   few frames are drawn, off screen, so that the ticks go
//                   as fast as they can. With no one at the keyboard, the
//                   bot plays.
//   --size WxH      the size of the picture when there is no window
//   --interface S   draw the interface from the script S.luau in
//                   assets/interface, not main.luau; with --headless, draw
//                   one, which otherwise is not drawn. text_sample draws a
//                   sheet of text, to see and check how text is drawn
//   --validate      have Vulkan's validation layers check every call, and
//                   fail if they report anything
//   --camera Y,P,D  put the camera Y radians round, P radians above the
//                   horizon and D metres from what it looks at with the
//                   character standing still, for a picture; it stays
//                   turned so, not settling in behind, until it is turned
//   --open-map      begin looking at the map, for a picture of it
//   --start E,S     in the world scene, a new player comes in E km east and
//                   S km south of the middle of the world; one who is kept
//                   comes back where they were
//
// The land of the world scene is checked by a program of its own:
// ersatsz-landcheck.
//
// In the dungeon, move with W, A, S and D or the arrow keys and jump with
// space; or use a gamepad's left stick and its bottom face button, with the
// right stick turning the camera. Drag with the right mouse button to turn the
// camera; the wheel moves it in and out. A click of the right mouse button, or
// the right stick clicked in, swings it back behind the character.
//
// F11, or Alt and Return, has the game fill the screen, as it does unless told
// otherwise, or puts it back in a window.
//
// E, or a gamepad's left face button, uses what is in front of the character
// and is brighter for it: a key, which they then hold, or the door it opens.
//
// I, or down on a gamepad's d-pad, shows what the character holds, in a window
// from which any of it can be used, on what is in front of the character if
// anything is, or put down. The game goes on meanwhile. I again, Escape or
// the right face button closes it.
//
// M, or up on a gamepad's d-pad, looks at the map, from far off and high up
// over the character, and the same again looks back: the character stands
// still meanwhile, and the camera turns and goes in and out as the one that
// follows the character does. Out in the open it shows the world; in a
// roofed place, the places of the dungeon, without their roofs.
//
// Several can play on the one screen, each in a part of it. Someone playing
// alone plays with the keyboard and every gamepad, whichever they like. For
// another to join, the menu has Add a player: they press something on
// the device they will play with, and then choose a character, one there is
// or a new one; from then on each has a device of their own. One leaves by holding Backspace, or
// the gamepad's back button, for a second, or by unplugging the gamepad.
//
// F, or a gamepad's top face button, has the character fly, and the same
// again has it stop: a way of getting about while the game is made, which
// the host does for whoever it lets. Flying, the character goes where it is
// pushed at one speed, through anything; space or the bottom face button
// takes it up, and C or the right face button down. Nothing else is other
// than it was: it stops flying wherever it is, and falls from there.
//
// R, or a gamepad's back button, takes the character back to where it
// started. The readout at the top left says where it is, in the terms
// --start takes.
//
// All of these are what the devices do unless the player has changed them:
// with Controls in the menu, or in the file that keeps it, bindings.luau
// in the game's own folder (src/client/controls.h).
//
// F12 saves what is on screen as the next unused screenshots/ersatsz-NNNN.png
// in the game's own folder for the user. Closing the window quits.
//
// Every session played in a window is recorded, to be played again with
// --replay, on this machine's host or on another's: the newest 20 are kept,
// in recordings in the game's own folder for the user, named by when they
// began. A recording holds what the client was told by its host, which has
// how every player looked at the world tick by tick, and for every frame
// how many ticks the world went on by (client/recording.h): nothing of the
// players' devices or the interface, and not the options, the settings or
// the build. Played again, it shows the world as it went, from where each
// player saw it, to within a tick. F12
// also marks the frame in the recording, and says which frame it is; the
// readout at the top left says it too. --replay FILE --frames N --headless
// --screenshot F draws that frame.
//
// What the game says of itself as it runs is its log (logging/logging.h):
// a file for each run, named by when it began, in logs in the game's own
// folder for the user, of which the newest 20 are kept. Without a window,
// unless it is a host, the log goes to the terminal, as --log - sends it;
// --log FILE sends it to FILE. The environment's ERSATSZ_LOG says which
// lines are written, as in ERSATSZ_LOG=warn,net=debug. A run that ends on
// an error says on the terminal where its log is.

#include "assets/assets.h"
#include "bindings/bindings.h"
#include "bindings/editor.h"
#include "client/client_fonts.h"
#include "client/controls.h"
#include "client/dated.h"
#include "client/host_connection.h"
#include "client/hosts.h"
#include "client/interface_events.h"
#include "client/recording.h"
#include "client/stage.h"
#include "fault/fault.h"
#include "fetch/fetch.h"
#include "game/host.h"
#include "image/png.h"
#include "interface/host.h"
#include "land/land.h"
#include "logging/logging.h"
#include "render/renderer.h"
#include "session/carry.h"
#include "settings/settings.h"
#include "sim/sim.h"
#include "tracy/Tracy.hpp"
#include "work/work.h"
#include "world/position.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

const logging::Tag kLog("client");

constexpr Uint64 kNanosecondsPerSecond = 1'000'000'000;

constexpr Uint64 kTickNanoseconds = kNanosecondsPerSecond / 60;
// With no window, only the last frames are drawn: this many, over which FSR 3
// gathers the picture as it does as a window shows them. At full size its
// jitter goes all the way round in as many.
constexpr Uint64 kFramesGathered = 8;
// After a long stall, catch up by at most this much instead of freezing to replay it all.
constexpr Uint64 kMaxCatchUpNanoseconds = kNanosecondsPerSecond / 4;
// How many recordings of play are kept: the newest.
constexpr std::size_t kRecordingsKept = 20;
// And how many logs.
constexpr std::size_t kLogsKept = 20;

const settings::Section kScreen("screen", "How the game is shown.");
// As the desktop itself does it, at the desktop's own size: a window with no
// borders over all of the screen, and on a Mac a space of its own.
const settings::Truth kFullscreen(kScreen, "fullscreen", true,
                                  "fill the screen; false for a window");
const settings::Number kMostFrames(kScreen, "max_frame_rate", 0.0F, 0.0F, 1000.0F,
                                   "the most frames a second drawn; 0 for as many as the "
                                   "screen shows");
const settings::Number kRenderScale(kScreen, "render_scale", 1.0F, 1.0F / 3.0F, 1.0F,
                                    "how much of the window's size, each way, the world is\n"
                                    "drawn at before FSR 3 brings it up to fill it; the\n"
                                    "interface is drawn at the window's own size");
const settings::Number kSharpening(kScreen, "sharpening", 0.8F, 0.0F, 1.0F,
                                   "how much the world is sharpened once it fills the window,\n"
                                   "as AMD's FSR 3 measures it: 1 the most, 0 the least,\n"
                                   "which is still a little");
const settings::Truth kHdr(kScreen, "hdr", true,
                           "send the screen HDR where the desktop has HDR on for it;\n"
                           "false for 8-bit sRGB always");
const settings::Number kLandLevels(kScreen, "land_levels", static_cast<float>(land::kLandLevels),
                                   1.0F, static_cast<float>(land::kMostLandLevels),
                                   "how far the land is drawn, in sizes of block: the first\n"
                                   "reaches 384 m and each after it twice as far, so 11\n"
                                   "reaches 393 km and each one fewer half as far",
                                   settings::Reload::AtStart);
const settings::Truth kWires(kScreen, "wires", false,
                             "draw the edges of every triangle over the picture, to show\n"
                             "how the world is made");
const settings::Section kInterfaceSection("interface", "The interface drawn over the game.");
const settings::Number kInterfaceScale(kInterfaceSection, "scale", 1.0F, 0.5F, 3.0F,
                                       "how big the interface is drawn, beside the size the\n"
                                       "screen asks for");
// Read by the interface's main.luau, which draws the readout.
const settings::Truth kReadout(kInterfaceSection, "readout", false,
                               "show how things stand at the top left: frames a second, how\n"
                               "long a frame takes to draw and a tick to run, and where the\n"
                               "character is");

struct Options {
    Uint64 frame_limit = 0; // zero means run until the window is closed
    const char* screenshot_path = nullptr;
    bool headless = false;
    bool validate = false;
    // The interface's script to start from, if one was asked for.
    std::optional<std::string> interface;
    bool bot = false;
    // Whether the world scene's land is as the map makes it, not level.
    bool map_land = false;
    // Whether to begin looking at the map.
    bool open_map = false;
    std::string scene = "world";
    // Which dungeon the made scene makes.
    std::uint64_t seed = 1;
    // Where the world is kept, if asked.
    std::optional<std::string> keep;
    std::optional<std::string> settings;
    std::optional<std::string> bindings;
    // The recording to play again, if one is asked for; and where the
    // session is recorded, if that is said.
    std::optional<std::string> replay;
    std::optional<std::string> record;
    // Where the log goes, if that is said.
    std::optional<std::string> log;
    render::Extent size{.width = 1280, .height = 720};
    // Where the camera is put, if anywhere is asked for: how far round, how
    // far above the horizon, and how far off.
    bool placed = false;
    std::array<double, 3> camera{};
    // Where the world scene starts, if anywhere is asked for: kilometres
    // east and south of the middle of the world.
    bool started = false;
    // Whether the host is made out to be some way off, and how far:
    // milliseconds each way, milliseconds more by chance, and how many in
    // a hundred are lost.
    bool far = false;
    // Whether a scene was asked for: with none, and nothing else that says
    // what to play, a window begins with the menu.
    bool scene_given = false;
    std::array<double, 2> start{};
    std::array<double, 3> away{};
    // Where to be a host with no window, and where others may join, if
    // asked: a port, or an address of this machine and a port. And the
    // host to join, if one is.
    std::optional<client::ListenAddress> serve;
    std::optional<client::ListenAddress> open;
    std::optional<std::string> join;
    // The name of the first player's account and of their character, for a
    // world that is kept, if they are said.
    std::optional<std::string> login;
    std::optional<std::string> character;
};

// Reads numbers with commas between, as many as there is room for. False if
// that is not what it is.
bool parse_numbers(const char* text, std::span<double> numbers) {
    for (double& number : numbers) {
        char* end = nullptr;
        number = std::strtod(text, &end);
        const bool last = &number == &numbers.back();
        if (end == text || *end != (last ? '\0' : ',')) {
            return false;
        }
        text = last ? end : std::next(end);
    }
    return true;
}

// Reads a size written like 1280x720. False if it is not one.
bool parse_size(const std::string& text, render::Extent& size) {
    constexpr unsigned long kLargest = 16384;
    const std::size_t separator = text.find('x');
    if (separator == std::string::npos) {
        return false;
    }
    const unsigned long width = std::strtoul(text.substr(0, separator).c_str(), nullptr, 10);
    const unsigned long height = std::strtoul(text.substr(separator + 1).c_str(), nullptr, 10);
    if (width == 0 || height == 0 || width > kLargest || height > kLargest) {
        return false;
    }
    size = {
        .width = static_cast<std::uint32_t>(width),
        .height = static_cast<std::uint32_t>(height),
    };
    return true;
}

// Takes an option that has a value, if `name` is one and the value will do.
// Says whether it was.
bool parse_valued(std::string_view name, const char* value, Options& options) {
    if (name == "--scene") {
        options.scene_given = true;
        // A seed after the name, as in made:7.
        const std::string_view scene = value;
        const std::size_t colon = scene.find(':');
        options.scene = scene.substr(0, colon);
        if (colon != std::string_view::npos) {
            char* end = nullptr;
            options.seed = std::strtoull(value + colon + 1, &end, 10);
            return end != value + colon + 1 && *end == '\0';
        }
    } else if (name == "--camera") {
        options.placed = parse_numbers(value, options.camera);
        return options.placed;
    } else if (name == "--start") {
        options.started = parse_numbers(value, options.start);
        return options.started;
    } else if (name == "--away") {
        options.far = parse_numbers(value, options.away);
        return options.far;
    } else if (name == "--screenshot") {
        options.screenshot_path = value;
    } else if (name == "--size") {
        return parse_size(value, options.size);
    } else if (name == "--character") {
        options.character = value;
    } else if (name == "--serve") {
        options.serve = client::parse_listen_address(value);
        return options.serve.has_value();
    } else if (name == "--open") {
        options.open = client::parse_listen_address(value);
        return options.open.has_value();
    } else if (name == "--join") {
        options.join = value;
    } else if (name == "--login") {
        options.login = value;
    } else if (name == "--keep") {
        options.keep = value;
    } else if (name == "--settings") {
        options.settings = value;
    } else if (name == "--bindings") {
        options.bindings = value;
    } else if (name == "--replay") {
        options.replay = value;
    } else if (name == "--record") {
        options.record = value;
    } else if (name == "--log") {
        options.log = value;
    } else if (name == "--interface") {
        options.interface = value;
    } else if (name == "--frames") {
        options.frame_limit = std::strtoull(value, nullptr, 10);
    } else {
        return false;
    }
    return true;
}

Options parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view name = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (name == "--headless") {
            options.headless = true;
        } else if (name == "--validate") {
            options.validate = true;
        } else if (name == "--bot") {
            options.bot = true;
        } else if (name == "--map-land") {
            options.map_land = true;
        } else if (name == "--open-map") {
            options.open_map = true;
        } else if (value != nullptr && parse_valued(name, value, options)) {
            ++i;
        } else {
            std::fprintf(stderr, "ersatsz: unknown option %s\n", argv[i]);
            std::exit(2);
        }
    }
    if (options.bot && options.scene != "dungeon" && options.scene != "made") {
        std::fprintf(stderr, "ersatsz: a bot plays only the scenes dungeon and made\n");
        std::exit(2);
    }
    return options;
}

// How the renderer reaches the window, without knowing SDL.
render::Window describe(SDL_Window* window) {
    render::Window described;
    Uint32 count = 0;
    const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&count);
    for (Uint32 i = 0; i < count; ++i) {
        described.instance_extensions.emplace_back(extensions[i]);
    }
    described.create_surface = [window](VkInstance_T* instance) -> VkSurfaceKHR_T* {
        VkSurfaceKHR_T* surface = nullptr;
        if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface)) {
            return nullptr;
        }
        return surface;
    };
    described.size_in_pixels = [window]() -> render::Extent {
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(window, &width, &height);
        return {
            .width = static_cast<std::uint32_t>(width),
            .height = static_cast<std::uint32_t>(height),
        };
    };
    described.hdr = [window]() -> render::Hdr {
        const SDL_PropertiesID properties = SDL_GetWindowProperties(window);
        if (!kHdr.get() ||
            !SDL_GetBooleanProperty(properties, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false)) {
            return {};
        }
        return {
            .on = true,
            .white = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 0.0F),
            .headroom = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 0.0F),
        };
    };
    return described;
}

// False once the player has asked to quit.
// What the person at the window has asked for besides playing.
// What is drawn over the stage's picture, and in what: the interface, if
// it is drawn, and what it is told.
struct Interface {
    client::ClientFonts type;
    std::optional<interface::Host> host;
    interface::Facts facts;
    // How many of the picture's pixels a unit of the window's is.
    float density = 1.0F;
};

struct Asked {
    bool quit = false;
    // To leave the game for the menu.
    bool leave = false;
    bool screenshot = false;
    // The window is on another screen, or its screen shows frames at
    // another rate.
    bool screen_changed = false;
    // To fill the screen or stop, as the player asked; and whether the
    // window has begun to or stopped, whoever asked.
    bool toggle_fullscreen = false;
    bool fullscreen_changed = false;
};

// Whether an event is a key that types something, while the interface wants
// something typed: it is that then, whatever else it is bound to.
bool types(const interface::Host* host, const SDL_Event& event) {
    return host != nullptr && host->wants_text() &&
           (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
           event.key.key >= SDLK_SPACE && (event.key.key & SDLK_SCANCODE_MASK) == 0 &&
           event.key.key != SDLK_DELETE;
}

// What is bound for the window itself, for each device: what is held on one
// is nothing to another. It sees what the devices do in the game too, so that
// what is held for something there is known here to be.
class WindowControls {
public:
    // What an event does, and whether it was something for the window. The
    // menu is the interface's to show, and the inventory's window its to
    // close, if the stage lets it have the event.
    bool takes(interface::Host* host, const client::Stage& stage, const SDL_Event& event,
               Asked& asked) {
        const std::optional<bindings::Device> from = bindings::device_of(event);
        if (!from) {
            return false;
        }
        OnDevice& device = devices_[*from];
        device.last = event;
        const bool taken = answer(host, stage, device, device.controls.handle(event), asked);
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            devices_.erase(*from);
        }
        return taken;
    }

    // What has been done by holding something.
    void waited(interface::Host* host, const client::Stage& stage, Asked& asked) {
        for (auto& [number, device] : devices_) {
            answer(host, stage, device, device.controls.waited(SDL_GetTicksNS()), asked);
            device.controls.ticked();
        }
    }

private:
    struct OnDevice {
        OnDevice() {
            controls.play({
                &client::kWorldLayer,
                &client::kMapLayer,
                &client::kInventoryLayer,
                &client::kWindowLayer,
            });
        }

        bindings::Player controls;
        // The last that was heard of it.
        SDL_Event last{};
    };

    static bool answer(interface::Host* host, const client::Stage& stage, const OnDevice& device,
                       const std::vector<bindings::Press>& presses, Asked& asked) {
        bool taken = false;
        for (const bindings::Press& press : presses) {
            if (press.times == 0 || types(host, device.last)) {
                continue;
            }
            if (press.action == &client::kTakeScreenshot) {
                asked.screenshot = true;
                taken = true;
            } else if (press.action == &client::kToggleFullscreen) {
                asked.toggle_fullscreen = true;
                taken = true;
            } else if ((press.action == &client::kShowMenu ||
                        press.action == &client::kCloseInventory) &&
                       host != nullptr && stage.can_interface_take(device.last)) {
                taken = host->event({.kind = "action", .name = press.action->key(), .text = ""}) ||
                        taken;
            }
        }
        return taken;
    }

    std::map<bindings::Device, OnDevice> devices_;
};

// Whether the interface, if there is one, takes an event: one the stage
// lets it have.
bool interface_takes(interface::Host* host, const client::Stage& stage, const SDL_Event& event) {
    if (host == nullptr || !stage.can_interface_take(event)) {
        return false;
    }
    const std::optional<interface::Event> given =
        client::convert_event(event, 1.0F / kInterfaceScale.get());
    return given && host->event(*given);
}

// While something is to be pressed to be bound, the editor of the bindings
// has it, and nothing else does (bindings::Editor). Otherwise
// what is bound for the window itself has each event first, then the
// interface, if there is one, and the stage is given what the interface
// leaves (client::StageEventFilter): what the window has done too, since it may
// have been done with something the stage knows to be held. The events for the stage go in
// `for_stage`, if there is one: none do while a recording is played.
Asked handle_events(interface::Host* host, const client::Stage& stage, WindowControls& controls,
                    bindings::Editor& editor, client::StageEventFilter& stage_filter,
                    std::vector<SDL_Event>* for_stage) {
    ZoneScopedN("events");
    Asked asked;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        const bool taken = editor.takes(event) || (!controls.takes(host, stage, event, asked) &&
                                                   interface_takes(host, stage, event));
        if (event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED ||
            event.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED) {
            asked.screen_changed = true;
        }
        if (event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
            event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) {
            asked.fullscreen_changed = true;
        }
        if (event.type == SDL_EVENT_QUIT) {
            asked.quit = true;
        }
        // A gamepad says what it does only once it is opened.
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            SDL_OpenGamepad(event.gdevice.which);
        } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            SDL_CloseGamepad(SDL_GetGamepadFromID(event.gdevice.which));
        }
        const std::optional<SDL_Event> passed = stage_filter.filter(event, taken);
        if (for_stage != nullptr && passed) {
            for_stage->push_back(*passed);
        }
    }
    editor.waited(SDL_GetTicksNS());
    controls.waited(host, stage, asked);
    return asked;
}

// The game's own folder for the user, made if it was not there:
// ~/.local/share/ersatsz on Linux, and its like elsewhere. SDL puts it in a
// folder for whoever made the game unless it is given none, as here.
std::optional<std::filesystem::path> own_folder() {
    char* own = SDL_GetPrefPath("", "ersatsz");
    if (own == nullptr) {
        return std::nullopt;
    }
    std::filesystem::path path(own);
    SDL_free(own);
    return path;
}

// Where the map of the world is, for the scene that is made from it.
std::string map_file() {
    return assets::find("world.map").string();
}

// Saves the frame just drawn as a PNG.
bool save_frame(render::Renderer& renderer, const char* path) {
    const render::Image frame = renderer.read_pixels();
    return image::save_png(frame.size.width, frame.size.height, frame.rgba, image::Layout::Rgba,
                           path);
}

// Saves the frame just drawn as the next unused numbered file in the folder
// screenshots in the game's own folder for the user, and says where.
void save_screenshot(render::Renderer& renderer) {
    ZoneScopedN("screenshot");
    const std::optional<std::filesystem::path> own = own_folder();
    if (!own) {
        logging::error(kLog, "there is no folder of the game's own to save in");
        return;
    }
    const std::filesystem::path folder = *own / "screenshots";
    std::error_code failed;
    std::filesystem::create_directories(folder, failed);
    for (int number = 1; number < 10000; ++number) {
        std::string digits = std::to_string(number);
        digits.insert(0, 4 - std::min<std::size_t>(digits.size(), 4), '0');
        const std::filesystem::path file = folder / ("ersatsz-" + digits + ".png");
        if (std::filesystem::exists(file, failed)) {
            continue;
        }
        const std::string path = std::filesystem::absolute(file, failed).string();
        if (save_frame(renderer, path.c_str())) {
            logging::info(kLog, "saved {}", path);
        } else {
            logging::error(kLog, "could not save {}", path);
        }
        return;
    }
}

// Times the world's ticks, to show how long one takes.
struct TickTimer {
    Uint64 nanoseconds = 0;
    Uint64 ticks = 0;
};

double mean_milliseconds(const TickTimer& timer) {
    if (timer.ticks == 0) {
        return 0.0;
    }
    return static_cast<double>(timer.nanoseconds) / 1e6 / static_cast<double>(timer.ticks);
}

void tick(client::Stage& stage, TickTimer& timer) {
    const Uint64 before = SDL_GetTicksNS();
    stage.run_tick();
    timer.nanoseconds += SDL_GetTicksNS() - before;
    timer.ticks += 1;
}

// Times the frames drawn in a window since the readout was last worked
// out: how fast they come, how long drawing them took, and how much of that
// was spent waiting on the graphics card and on the screen rather than
// working.
struct FrameTimer {
    Uint64 since = 0;
    Uint64 frames = 0;
    Uint64 drawing = 0;
    render::Waited waited;
};

// How the frames have been going, worked out every kReadoutEvery for the
// interface to show: often enough to follow, and seldom enough to read.
struct Readout {
    double fps = 0.0;
    double drawing_ms = 0.0;
    double gpu_ms = 0.0;
    double screen_ms = 0.0;
};

constexpr Uint64 kReadoutEvery = kNanosecondsPerSecond / 2;

// Works out the readout again if it is time to, from the frames timed
// since it was last worked out.
void read_out(FrameTimer& frames, std::optional<Readout>& readout) {
    const Uint64 now = SDL_GetTicksNS();
    if (now - frames.since < kReadoutEvery || frames.frames == 0) {
        return;
    }
    const auto count = static_cast<double>(frames.frames);
    const auto milliseconds = [&](Uint64 nanoseconds) {
        return static_cast<double>(nanoseconds) / 1e6 / count;
    };
    readout = Readout{
        .fps = count * 1e9 / static_cast<double>(now - frames.since),
        .drawing_ms = milliseconds(frames.drawing),
        .gpu_ms = milliseconds(frames.waited.gpu),
        .screen_ms = milliseconds(frames.waited.screen),
    };
    frames = {.since = now, .frames = 0, .drawing = 0, .waited = {}};
}

// What the interface is told each frame: see interface/facts.h.
interface::Facts interface_facts(const client::Stage& stage, const TickTimer& timer,
                                 const std::optional<Readout>& readout, Uint64 frame) {
    interface::Facts facts;
    facts.frame = frame;
    stage.fill_facts(facts);
    if (readout) {
        facts.timing = interface::Timing{
            .fps = readout->fps,
            .drawing_ms = readout->drawing_ms,
            .gpu_ms = readout->gpu_ms,
            .screen_ms = readout->screen_ms,
            .tick_ms = mean_milliseconds(timer),
        };
    }
    return facts;
}

// Where the world scene was asked to start, if it was.
std::optional<world::Cell> world_start(const Options& options) {
    if (!options.started) {
        return std::nullopt;
    }
    const auto cells = [](double kilometres) {
        return static_cast<std::int32_t>(std::lround(kilometres * 1000.0 * world::kCellsPerMetre));
    };
    return world::Cell(cells(options.start[0]), 0, cells(options.start[1]));
}

// How far off the host is made out to be, if it is, in ticks.
std::optional<client::SimulatedLag> away(const Options& options) {
    if (!options.far) {
        return std::nullopt;
    }
    const auto ticks = [](double milliseconds) {
        return static_cast<int>(
            std::lround(std::max(milliseconds, 0.0) * sim::kTicksPerSecond / 1000.0));
    };
    return client::SimulatedLag{
        .delay = ticks(options.away[0]),
        .jitter = ticks(options.away[1]),
        .loss = static_cast<float>(std::clamp(options.away[2], 0.0, 100.0) / 100.0),
        .map = map_file(),
    };
}

// Whether a bot plays, which it does when asked and with no one at the
// keyboard: that is, with --headless.
bool bot_plays(const Options& options) {
    return options.bot || options.headless;
}

// Whether the session is recorded: with a window, or where that is asked
// for; and not a recording being played.
bool recorded(const Options& options) {
    return (!options.headless || options.record) && !options.replay;
}

// Where the world is kept, if it is: where asked, or in the game's own
// folder for the user, or with --headless nowhere. It is the same world
// whether it is played alone or by others too.
std::optional<std::filesystem::path> where_kept(const Options& options) {
    if (options.keep) {
        if (*options.keep == "-") {
            return std::nullopt;
        }
        return std::filesystem::path(*options.keep);
    }
    if (options.headless) {
        return std::nullopt;
    }
    return own_folder();
}

// Where the settings or the bindings are read from, if they are: where
// `asked`, or the file `usual` in the game's own folder for the user, or with
// --headless nowhere unless a recording is played.
std::optional<std::filesystem::path>
where_set(const Options& options, const std::optional<std::string>& asked, const char* usual) {
    if (asked) {
        if (*asked == "-") {
            return std::nullopt;
        }
        return std::filesystem::path(*asked);
    }
    if (options.headless && !options.replay) {
        return std::nullopt;
    }
    const std::optional<std::filesystem::path> own = own_folder();
    if (!own) {
        return std::nullopt;
    }
    return *own / usual;
}

// How the stage's own host is reached.
client::HostOptions reaching(const Options& options) {
    return {
        .lag = away(options),
        .listen = options.open,
        .keep_time = options.headless,
        .record = recorded(options),
        .user_folder = where_kept(options),
    };
}

// The player's password, for a client with no window: a line of what the
// program is given to read. With a window it is asked for as they join.
std::optional<std::string> read_password() {
    std::string password;
    return std::getline(std::cin, password) && !password.empty() ? std::optional(password)
                                                                 : std::nullopt;
}

// Who plays: the first as was said, if it was; and whether there is anyone
// to ask, which there is with a window.
client::PlayerSetup who_plays(const Options& options) {
    client::PlayerSetup who{
        .first = {.account = options.login, .password = {}, .character = options.character},
        .can_ask = !options.headless,
    };
    if (options.headless) {
        who.first.password = read_password;
    }
    return who;
}

// How the world scene is set up, its world kept in `keep` if anywhere.
client::WorldSetup world_setup(const Options& options,
                               const std::optional<std::filesystem::path>& keep) {
    return {
        .players = who_plays(options),
        .map = map_file(),
        .save_folder = keep,
        .host = reaching(options),
        .levels = static_cast<int>(std::lround(kLandLevels.get())),
        .start = world_start(options),
        .flat = !options.map_land,
        .deterministic = options.headless,
    };
}

// The host of the scene asked for, for a host with no window: nothing if
// there is no such scene, or it has no host.
std::unique_ptr<session::Server> make_host(const Options& options,
                                           const std::optional<std::filesystem::path>& keep) {
    if (options.scene == "dungeon") {
        return client::create_level_host(game::first_dungeon_recipe(), options.bot);
    }
    if (options.scene == "made") {
        return client::create_level_host(
            game::made_dungeon_recipe(options.seed, world::Cell(4, 8, 4)), options.bot);
    }
    if (options.scene == "land") {
        return client::create_level_host(
            game::trial_land_recipe(static_cast<int>(std::lround(kLandLevels.get()))), false);
    }
    return options.scene == "world" ? client::create_world_host(world_setup(options, keep))
                                    : nullptr;
}

// The host to join, as it was asked for: a machine, and a port after a
// colon if it is not the usual one.
client::JoinSetup join_setup(const Options& options) {
    client::JoinSetup setup{
        .host = {},
        .port = session::kPort,
        .map = map_file(),
        .players = who_plays(options),
        .deterministic = options.headless,
        .keep_time = options.headless,
        .record = recorded(options),
        .user_folder = where_kept(options),
    };
    client::parse_join_address(options.join.value_or(std::string()), session::kPort, setup);
    return setup;
}

// The stage asked for, its world kept in `keep` if anywhere.
std::unique_ptr<client::Stage> make_stage(const Options& options, render::Renderer& renderer,
                                          const std::optional<std::filesystem::path>& keep) {
    if (options.join) {
        return client::make_joined_stage(renderer, join_setup(options));
    }
    if (options.scene == "dungeon") {
        return client::make_dungeon_stage(renderer, bot_plays(options), reaching(options));
    }
    const int levels = static_cast<int>(std::lround(kLandLevels.get()));
    if (options.scene == "made") {
        // In an envelope of 4 columns eastwards, 8 floors and 4 columns
        // southwards.
        return client::make_generated_stage(renderer, options.seed, world::Cell(4, 8, 4),
                                            bot_plays(options), reaching(options));
    }
    if (options.scene == "land") {
        return client::make_land_stage(renderer, levels, options.headless, reaching(options));
    }
    if (options.scene == "world") {
        return client::make_world_stage(renderer, world_setup(options, keep));
    }
    return nullptr;
}

// The stage that was asked for, with its camera put where it was asked to be;
// or nothing, having said why not.
std::unique_ptr<client::Stage> placed_stage(const Options& options, render::Renderer& renderer,
                                            const std::optional<std::filesystem::path>& keep) {
    std::unique_ptr<client::Stage> stage = make_stage(options, renderer, keep);
    if (stage == nullptr && options.join) {
        // Why not has been said.
    } else if (stage == nullptr && options.scene == "world") {
        logging::error(kLog, "the world could not be begun");
    } else if (stage == nullptr) {
        logging::error(kLog, "there is no scene called {}", options.scene);
    } else {
        if (options.placed) {
            stage->set_camera(static_cast<float>(options.camera[0]),
                              static_cast<float>(options.camera[1]),
                              static_cast<float>(options.camera[2]));
        }
        if (options.open_map) {
            stage->open_map();
        }
    }
    return stage;
}

SDL_Window* open_window() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        return nullptr;
    }
    if (const char* library = render::vulkan_library()) {
        SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, library);
    }
    // The size is the window's when it does not fill the screen.
    return SDL_CreateWindow("ersatsz", 1280, 720,
                            SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN |
                                SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                (kFullscreen.get() ? SDL_WINDOW_FULLSCREEN : 0));
}

// When the last frame was, and how much time has passed that the world has
// not yet been advanced through.
struct Clock {
    Uint64 previous = 0;
    Uint64 unsimulated = 0;
};

// A frame to play: how many ticks the world goes on by in it, how long what
// is only seen goes on by, and how far between ticks it is drawn; and what
// comes to the stage for it, which is what came from the players' devices
// and what the interface asked, or the frame of a recording being played.
struct Frame {
    std::uint32_t ticks = 0;
    float seconds = 0.0F;
    float between = 1.0F;
    std::vector<SDL_Event> events;
    std::vector<interface::Request> requests;
    const client::RecordedFrame* recorded = nullptr;
};

// The world advances in fixed ticks however long a frame took; what is
// only seen goes on by as long as the frame took. The frame to play now:
// how many ticks are due, how long it has been since the last frame, and
// how far the time left over goes towards the next tick.
Frame due(Clock& clock) {
    const Uint64 now = SDL_GetTicksNS();
    const Uint64 passed = SDL_min(now - clock.previous, kMaxCatchUpNanoseconds);
    clock.previous = now;
    clock.unsimulated = SDL_min(clock.unsimulated + passed, kMaxCatchUpNanoseconds);
    const Uint64 ticks = clock.unsimulated / kTickNanoseconds;
    clock.unsimulated -= ticks * kTickNanoseconds;
    return {
        .ticks = static_cast<std::uint32_t>(ticks),
        .seconds = static_cast<float>(static_cast<double>(passed) /
                                      static_cast<double>(kNanosecondsPerSecond)),
        .between = static_cast<float>(static_cast<double>(clock.unsimulated) /
                                      static_cast<double>(kTickNanoseconds)),
        .events = {},
        .requests = {},
        .recorded = nullptr,
    };
}

// Where what happens comes from besides the stage itself: someone playing,
// recorded if `recorder` is; or a recording played again.
struct Session {
    client::Recorder* recorder = nullptr;
    std::filesystem::path recorded_to;
    const client::Recording* replay = nullptr;
    // Whether it began at the menu, which it can be left for.
    bool from_menu = false;
};

// The next frame to play, and what comes to the stage for it: the next of
// the recording played, if one is, or nothing if that is over; with no
// window, a tick a frame, drawn as the tick leaves it; and otherwise as the
// clock says.
std::optional<Frame> next_frame(const Options& options, const Session& session, Clock& clock,
                                Uint64 frame, std::vector<SDL_Event> events,
                                std::vector<interface::Request> requests) {
    if (session.replay != nullptr) {
        if (frame >= session.replay->frames.size()) {
            return std::nullopt;
        }
        const client::RecordedFrame& recorded = session.replay->frames[frame];
        return Frame{
            .ticks = recorded.ticks,
            .seconds = recorded.seconds,
            .between = recorded.tick_fraction,
            .events = {},
            .requests = {},
            .recorded = &recorded,
        };
    }
    // With no window, a tick a frame, drawn as the tick leaves it.
    Frame now = due(clock);
    if (options.headless) {
        now.ticks = 1;
        now.seconds = sim::kTickSeconds;
        now.between = 1.0F;
    }
    now.events = std::move(events);
    now.requests = std::move(requests);
    return now;
}

// The recording asked to be played, if one is, having said what is in it;
// nothing, having said why, if it cannot be read.
bool read_replay(const Options& options, std::optional<client::Recording>& replay) {
    if (!options.replay) {
        return true;
    }
    replay = client::read_recording(*options.replay);
    if (!replay) {
        logging::error(kLog, "{} is not a recording that can be read", *options.replay);
        return false;
    }
    std::string marks;
    for (std::size_t i = 0; i < replay->frames.size(); ++i) {
        if (replay->frames[i].marked) {
            marks += (marks.empty() ? "; marked at frame " : ", ") + std::to_string(i + 1);
        }
    }
    logging::info(kLog, "playing {} frames of {}{}", replay->frames.size(), *options.replay, marks);
    return true;
}

// Draws what the stage shows now, and what goes over it. False, having said
// why, if it could not.
bool draw(render::Renderer& renderer, const client::Stage& stage, Interface& interface) {
    ZoneScopedN("drawing");
    render::Picture picture;
    picture.panes = stage.get_panes();
    picture.render_scale = kRenderScale.get();
    picture.sharpening = kSharpening.get();
    if (interface.host) {
        ZoneScopedN("interface");
        interface.host->poll();
        const render::Extent size = renderer.picture_size();
        interface.host->frame(interface.facts, static_cast<float>(size.width),
                              static_cast<float>(size.height),
                              interface.density * kInterfaceScale.get(), picture.overlay);
    }
    client::upload_glyphs(renderer, interface.type.fonts);
    if (!renderer.draw(picture)) {
        logging::error(kLog, "{}", renderer.error());
        return false;
    }
    return true;
}

// Waits, if frames are coming faster than max_frame_rate allows, until the
// next may begin; `began` is when the last one did, and becomes when this
// one does. How long it waited, in nanoseconds.
Uint64 hold_to_rate(Uint64& began) {
    const Uint64 before = SDL_GetTicksNS();
    const float most = kMostFrames.get();
    if (most > 0.0F) {
        const auto gap = static_cast<Uint64>(static_cast<double>(kNanosecondsPerSecond) /
                                             static_cast<double>(most));
        const Uint64 gone = SDL_GetTicksNS() - began;
        if (gone < gap) {
            SDL_DelayPrecise(gap - gone);
        }
    }
    began = SDL_GetTicksNS();
    return began - before;
}

// Draws what the stage shows now, timing it. False, having said why, if it
// could not.
bool timed_draw(render::Renderer& renderer, const client::Stage& stage, Interface& interface,
                FrameTimer& frames) {
    const Uint64 before = SDL_GetTicksNS();
    const bool drew = draw(renderer, stage, interface);
    frames.drawing += SDL_GetTicksNS() - before;
    const render::Waited waited = renderer.waited();
    frames.waited.gpu += waited.gpu;
    frames.waited.screen += waited.screen;
    frames.frames += 1;
    return drew;
}

// How long the screen a window is on shows a frame for, in milliseconds: 0
// with no window, or if the screen does not say.
double screen_period(SDL_Window* window) {
    if (window == nullptr) {
        return 0.0;
    }
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    return mode != nullptr && mode->refresh_rate > 0.0F
               ? 1000.0 / static_cast<double>(mode->refresh_rate)
               : 0.0;
}

// How long a frame should be, in milliseconds: as long as the screen shows
// one for, or longer if max_frame_rate has fewer drawn.
double frame_period(double screen) {
    const float most = kMostFrames.get();
    return most > 0.0F ? std::max(screen, 1000.0 / static_cast<double>(most)) : screen;
}

double milliseconds(Uint64 nanoseconds) {
    return static_cast<double>(nanoseconds) / 1e6;
}

// The frames of a session in a window, as they are measured for the work
// that is done a little a frame (work/work.h): how long the window's
// screen shows a frame for, and when the frame that is going on began.
// With no window nothing is measured.
struct Measure {
    SDL_Window* window = nullptr;
    double screen = 0.0;
    Uint64 began = 0;
};

Measure begin_measure(SDL_Window* window) {
    work::paced(window != nullptr);
    return {.window = window, .screen = screen_period(window), .began = SDL_GetTicksNS()};
}

// The frame numbered `frame` is over: it waited `held` nanoseconds for its
// turn, besides what drawing it waited, and its ticks took `ticked`.
void measure_frame(Measure& measure, const render::Renderer& renderer, const Asked& asked,
                   Uint64 frame, Uint64 held, Uint64 ticked) {
    ZoneScopedN("measuring");
    if (measure.window == nullptr) {
        return;
    }
    if (asked.screen_changed) {
        measure.screen = screen_period(measure.window);
    }
    const Uint64 ended = SDL_GetTicksNS();
    const render::Waited waited = renderer.waited();
    work::frame_over({
        .number = frame,
        .length = milliseconds(ended - measure.began),
        .waited = milliseconds(held + waited.gpu + waited.screen),
        .ticks = milliseconds(ticked),
        .period = frame_period(measure.screen),
    });
    measure.began = ended;
}

// Gives the stage what came to it for a frame, ticks the world on, and moves
// what is only seen on to the frame.
void step(client::Stage& stage, TickTimer& timer, const Frame& now) {
    if (now.recorded != nullptr) {
        stage.replay_frame(now.recorded->tape);
    }
    for (const SDL_Event& event : now.events) {
        stage.handle_event(event);
    }
    for (const interface::Request& request : now.requests) {
        stage.handle_request(request);
    }
    for (std::uint32_t i = 0; i < now.ticks; ++i) {
        tick(stage, timer);
    }
    stage.update_frame(now.seconds, now.between);
}

// Plays the next frame on the stage, counting it in `frame`, and gives back
// what came to the stage for it: nothing once the recording played is over,
// which it says when it first is.
std::optional<Frame> advance(const Options& options, const Session& session, client::Stage& stage,
                             TickTimer& timer, Clock& clock, Uint64& frame, bool& over,
                             std::vector<SDL_Event> events,
                             std::vector<interface::Request> requests) {
    ZoneScopedN("ticks");
    if (over) {
        return std::nullopt;
    }
    std::optional<Frame> now =
        next_frame(options, session, clock, frame, std::move(events), std::move(requests));
    if (!now) {
        logging::info(kLog, "the recording is over, at frame {}", frame);
        over = true;
        return std::nullopt;
    }
    step(stage, timer, *now);
    frame += 1;
    return now;
}

// Puts frame number `frame`, just drawn, in the recording being made, if
// one is: marked if a screenshot was asked for, which says so.
void record(const Session& session, const Asked& asked, const Frame& played, client::Stage& stage,
            Uint64 frame) {
    ZoneScopedN("recording");
    if (session.recorder == nullptr) {
        if (asked.screenshot) {
            logging::info(kLog, "that is frame {}", frame);
        }
        return;
    }
    const client::RecordedFrame now{
        .ticks = played.ticks,
        .seconds = played.seconds,
        .tick_fraction = played.between,
        .marked = asked.screenshot,
        .tape = stage.take_tape().value_or(std::string()),
    };
    session.recorder->add_frame(now);
    // Numbered as the recording is, which begins after whatever came
    // before it in the session, such as the menu.
    if (now.marked) {
        logging::info(kLog, "marked frame {} of {}", session.recorder->get_frame_count(),
                      session.recorded_to.string());
    }
}

// Takes what has been asked of the program itself out of what the interface
// has asked: to quit, as the window may be asked to as well, and to leave for
// the menu.
void hear_leaving(std::vector<interface::Request>& requests, Asked& asked) {
    std::erase_if(requests, [&](const interface::Request& each) {
        const bool quit = std::holds_alternative<interface::Quit>(each);
        const bool leave = std::holds_alternative<interface::MainMenu>(each);
        asked.quit = asked.quit || quit;
        asked.leave = asked.leave || leave;
        return quit || leave;
    });
}

// What the interface has asked of the stage, and not of the program or the
// editor of the bindings, which do it here, in handling the frame's events
// or in drawing the frame before: nothing while a recording is played,
// which nobody plays.
std::vector<interface::Request> requests_of(Interface& interface, bindings::Editor& editor,
                                            const Session& session, Asked& leaving) {
    if (!interface.host) {
        return {};
    }
    std::vector<interface::Request> requests = interface.host->take_requests();
    hear_leaving(requests, leaving);
    std::erase_if(requests, [&](const interface::Request& asked) {
        return editor.request(asked, SDL_GetTicksNS());
    });
    if (session.replay != nullptr) {
        requests.clear();
    }
    return requests;
}

// Starts the interface: its type, and with a window, or when one is asked
// for, its scripts. False, having said why, if the type cannot be read.
bool start_interface(const Options& options, Interface& interface) {
    if (!client::load_fonts(interface.type)) {
        logging::error(kLog, "the interface's font could not be read");
        return false;
    }
    if (!options.headless || options.interface) {
        interface.host.emplace(assets::find("interface"), options.interface.value_or("main"),
                               interface.type.fonts, interface.type.sans);
    }
    return true;
}

// Tells the interface how things stand, the frames' readout worked out
// again first if it is time to, with a window.
void tell_interface(const Options& options, const client::Stage& stage, const TickTimer& timer,
                    Uint64 frame, FrameTimer& frames, std::optional<Readout>& readout,
                    const bindings::Editor& editor, const Session& session, Interface& interface) {
    ZoneScopedN("telling the interface");
    if (!options.headless) {
        read_out(frames, readout);
    }
    interface.facts = interface_facts(stage, timer, readout, frame);
    interface.facts.may_leave = session.from_menu;
    interface.facts.controls = editor.tell(SDL_GetTicksNS());
}

// Keeps the interface's density that of the screen the window is on, the
// window taking text when the interface wants it, and the mouse held where it
// is while a player turns something with it.
void follow_window(SDL_Window* window, const client::Stage& stage, Interface& interface) {
    if (window == nullptr) {
        return;
    }
    if (stage.is_capturing_mouse() != SDL_GetWindowRelativeMouseMode(window)) {
        SDL_SetWindowRelativeMouseMode(window, stage.is_capturing_mouse());
    }
    const float density = SDL_GetWindowPixelDensity(window);
    interface.density = density > 0.0F ? density : 1.0F;
    const bool wanted = interface.host && interface.host->wants_text();
    if (wanted != SDL_TextInputActive(window)) {
        if (wanted) {
            SDL_StartTextInput(window);
        } else {
            SDL_StopTextInput(window);
        }
    }
}

// Whether the window fills the screen.
bool fills_screen(SDL_Window* window) {
    return window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

// Sets whether the window is to fill the screen, for the next start too.
void set_fullscreen(bool on) {
    if (on == kFullscreen.get()) {
        return;
    }
    if (const std::optional<std::string> why = settings::set(kFullscreen, {on}, true)) {
        logging::warn(kLog, "screen.fullscreen was not kept: {}", *why);
    }
}

// Has the window fill the screen or not, as the setting says; `filling` is
// what it was last asked to do, or did. The system has ways of its own to
// change it, such as the green button on a Mac or a window's menu: the
// setting follows those.
void follow_fullscreen(SDL_Window* window, const Asked& asked, bool& filling) {
    if (window == nullptr) {
        return;
    }
    if (asked.fullscreen_changed) {
        filling = fills_screen(window);
        set_fullscreen(filling);
    }
    if (asked.toggle_fullscreen) {
        set_fullscreen(!kFullscreen.get());
    }
    if (kFullscreen.get() != filling) {
        filling = kFullscreen.get();
        if (!SDL_SetWindowFullscreen(window, filling)) {
            logging::warn(kLog, "the window could not {} the screen: {}",
                          filling ? "fill" : "stop filling", SDL_GetError());
        }
    }
}

// Has the stage draw the edges of triangles as the setting says, now that
// `wires` says whether it does.
void follow_wires(client::Stage& stage, bool& wires) {
    if (kWires.get() != wires) {
        wires = kWires.get();
        stage.show_wireframe(wires);
    }
}

// Ticks and draws frames until told to stop, the frames asked for are done
// or the recording played is over, counting them in `frame`. A recording
// played in a window stays on its last frame until the window is closed;
// with no window, its last frame is the last drawn. False, and says why, if
// a frame could not be drawn. `asked` is what was asked in the last frame.
bool play(const Options& options, render::Renderer& renderer, client::Stage& stage,
          SDL_Window* window, TickTimer& timer, Uint64& frame, const Session& session,
          Asked& asked) {
    Interface interface;
    if (!start_interface(options, interface)) {
        return false;
    }
    bool wires = kWires.get();
    stage.show_wireframe(wires);
    bool filling = fills_screen(window);
    Clock clock{.previous = SDL_GetTicksNS(), .unsimulated = 0};
    FrameTimer frames{.since = SDL_GetTicksNS(), .frames = 0, .drawing = 0, .waited = {}};
    std::optional<Readout> readout;
    Uint64 began = SDL_GetTicksNS();
    bool over = false;
    bool running = true;
    client::StageEventFilter stage_filter;
    WindowControls controls;
    bindings::Editor editor(
        {&client::kWorldLayer, &client::kMapLayer, &client::kInventoryLayer, &client::kWindowLayer},
        client::kWindowLayer, client::kShowMenu);
    // In a window the frames are paced, and each is measured: work that is
    // done a little a frame has what they leave spare.
    Measure measure = begin_measure(options.headless ? nullptr : window);
    while (running) {
        settings::poll();
        settings::poll(bindings::kBindings);
        follow_wires(stage, wires);
        asked = {};
        std::vector<SDL_Event> events;
        follow_window(window, stage, interface);
        Uint64 held = 0;
        if (!options.headless) {
            held = hold_to_rate(began);
            asked =
                handle_events(interface.host ? &*interface.host : nullptr, stage, controls, editor,
                              stage_filter, session.replay == nullptr ? &events : nullptr);
        }
        follow_fullscreen(window, asked, filling);
        std::vector<interface::Request> requests = requests_of(interface, editor, session, asked);
        const Uint64 ticked = timer.nanoseconds;
        const std::optional<Frame> now = advance(options, session, stage, timer, clock, frame, over,
                                                 std::move(events), std::move(requests));
        tell_interface(options, stage, timer, frame, frames, readout, editor, session, interface);
        if (over && options.headless) {
            return draw(renderer, stage, interface);
        }

        // With no window, only the last frames are wanted.
        const bool last = options.frame_limit != 0 && frame + kFramesGathered > options.frame_limit;
        if ((!options.headless || last) && !timed_draw(renderer, stage, interface, frames)) {
            return false;
        }
        if (asked.screenshot) {
            save_screenshot(renderer);
        }
        if (now) {
            record(session, asked, *now, stage, frame);
        }
        measure_frame(measure, renderer, asked, frame, held, timer.nanoseconds - ticked);
        running = !asked.quit && !asked.leave && !stage.is_finished() &&
                  (options.frame_limit == 0 || frame < options.frame_limit);
        FrameMark;
    }
    return true;
}

// Whether the game begins with its menu: in a window, when nothing says
// what to play. And with the scene menu asked for, to see it.
bool begins_with_menu(const Options& options) {
    if (options.scene == "menu") {
        return true;
    }
    return !options.headless && !options.scene_given && !options.replay && !options.join &&
           !options.open && !options.bot && !options.far;
}

// Begins recording what is played on a stage, if it has anything to keep
// of what goes between it and its host: where that was asked, or as the
// next recording in the game's own folder.
void start_recording(const Options& options, client::Stage& stage, client::Recorder& recorder,
                     Session& session) {
    session.recorder = nullptr;
    const std::optional<std::string> before = stage.take_tape();
    const std::optional<std::filesystem::path> own = own_folder();
    if (!before || (!options.record && !own)) {
        return;
    }
    const std::filesystem::path path =
        options.record ? std::filesystem::path(*options.record)
                       : client::prepare_dated_path(*own / "recordings", ".rec", kRecordingsKept);
    if (recorder.start(path, *before)) {
        session.recorder = &recorder;
        session.recorded_to = path;
        logging::info(kLog, "recording to {}", path.string());
    } else {
        logging::error(kLog, "could not record to {}", path.string());
    }
}

// The stage of what was chosen at the menu: the world, alone or with
// others let in; or a host that was joined. Nothing if it could not be
// begun; `taken` is then whether the world is open already.
std::unique_ptr<client::Stage> chosen_stage(const Options& options, render::Renderer& renderer,
                                            client::MenuStage& menu,
                                            const std::optional<std::filesystem::path>& keep,
                                            bool& taken) {
    if (menu.get_choice() == client::MenuStage::Choice::Join) {
        return menu.take_joined();
    }
    client::WorldSetup setup = world_setup(options, keep);
    if (menu.get_choice() == client::MenuStage::Choice::Host) {
        setup.host.listen = menu.get_listen_address();
    }
    return client::make_world_stage(renderer, setup, &taken);
}

// A host with no window, no renderer and nobody playing here: only the
// host, found where it was asked to be. The program's result.
int serve(const Options& options, const client::ListenAddress& where) {
    std::unique_ptr<session::Server> host = make_host(options, where_kept(options));
    if (!host) {
        logging::error(kLog, "the scene {} could not be begun", options.scene);
        return 1;
    }
    // Its keys are those kept beside its world, if that is kept: the same
    // that the game shows when it is the host, since the passwords of the
    // world's accounts are worked with the key its host shows.
    const std::optional<std::filesystem::path> keep = where_kept(options);
    return client::run_server(std::move(host), where,
                              keep ? std::optional(*keep / "identity.key") : std::nullopt);
}

// What playing a stage is given, whichever stage it is.
struct Playing {
    const Options& options;
    render::Renderer& renderer;
    SDL_Window* window;
    TickTimer& timer;
    Uint64& frame;
};

// The menu first, and then the stage of what is chosen there; the menu is
// back if that comes to nothing. Nothing if the player leaves from the
// menu; and `good` is false if a frame could not be drawn.
std::unique_ptr<client::Stage> stage_from_menu(const Playing& playing,
                                               const std::optional<std::filesystem::path>& keep,
                                               const Session& session, bool& good) {
    const std::unique_ptr<client::MenuStage> menu =
        client::make_menu_stage(playing.renderer, join_setup(playing.options));
    std::unique_ptr<client::Stage> stage;
    while (!stage) {
        // The menu has no host, and nothing of it is recorded.
        Asked asked;
        good = play(playing.options, playing.renderer, *menu, playing.window, playing.timer,
                    playing.frame, session, asked);
        if (!good || asked.quit || menu->get_choice() == client::MenuStage::Choice::Nothing) {
            return nullptr;
        }
        bool taken = false;
        stage = chosen_stage(playing.options, playing.renderer, *menu, keep, taken);
        if (!stage) {
            menu->show_error(taken ? "This world is already open."
                                   : "That could not be begun: the log says why.");
        }
    }
    return stage;
}

// The menu, and then what is chosen there; and the menu again once that is
// left for it, or over, as it is when nobody joins it after all. False if a frame could
// not be drawn.
bool play_from_menu(const Playing& playing, const std::optional<std::filesystem::path>& keep,
                    client::Recorder& recorder, Session& session) {
    session.from_menu = true;
    bool good = true;
    bool again = true;
    while (good && again) {
        session.recorder = nullptr;
        const std::unique_ptr<client::Stage> stage = stage_from_menu(playing, keep, session, good);
        if (!stage) {
            break;
        }
        start_recording(playing.options, *stage, recorder, session);
        Asked asked;
        good = play(playing.options, playing.renderer, *stage, playing.window, playing.timer,
                    playing.frame, session, asked);
        again = !asked.quit && (asked.leave || stage->is_finished());
    }
    return good;
}

// Sends the log where it goes: where it was asked to; or, with a window or
// as a host with none, to the next file in logs in the game's own folder.
// Otherwise it stays on the terminal. The file it goes to, if it is one.
std::optional<std::filesystem::path> start_log(const Options& options) {
    std::optional<std::filesystem::path> file;
    if (options.log) {
        if (*options.log != "-") {
            file = *options.log;
        }
    } else if (!options.headless) {
        if (const std::optional<std::filesystem::path> own = own_folder()) {
            file = client::prepare_dated_path(*own / "logs", ".log", kLogsKept);
        }
    }
    if (file && !logging::to(*file)) {
        logging::error(kLog, "the log could not be written to {}", file->string());
        file.reset();
    }
    // Lines say how long after the start they were said: this says when
    // that was.
    SDL_Time now = 0;
    SDL_DateTime when{};
    if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &when, true)) {
        logging::info(kLog, "begun {:04}-{:02}-{:02} at {:02}:{:02}:{:02}, build {}", when.year,
                      when.month, when.day, when.hour, when.minute, when.second, session::kBuild);
    }
    return file;
}

int run(const Options& options) {
    std::optional<client::Recording> replay;
    if (!read_replay(options, replay)) {
        return 1;
    }
    settings::load(where_set(options, options.settings, "settings.luau"));
    settings::load(where_set(options, options.bindings, "bindings.luau"), bindings::kBindings);
    // What the game does not carry, before anything wants it.
    if (!fetch::update_cache()) {
        return 1;
    }
    if (options.serve) {
        return serve(options, *options.serve);
    }
    SDL_Window* window = nullptr;
    render::Options render_options;
    render_options.validation = options.validate;
    render_options.size = options.size;
    if (!options.headless) {
        window = open_window();
        if (window == nullptr) {
            logging::error(kLog, "could not open a window: {}", SDL_GetError());
            return 1;
        }
        render_options.window = describe(window);
    }

    std::string error;
    const std::unique_ptr<render::Renderer> renderer =
        render::Renderer::create(render_options, error);
    if (renderer == nullptr) {
        logging::error(kLog, "{}", error);
        return 1;
    }
    const std::optional<std::filesystem::path> keep = where_kept(options);
    client::Recorder recorder;
    Session session;
    if (replay) {
        session.replay = &*replay;
    }
    TickTimer timer;
    Uint64 frame = 0;
    const Playing playing{
        .options = options,
        .renderer = *renderer,
        .window = window,
        .timer = timer,
        .frame = frame,
    };
    bool good = true;
    if (begins_with_menu(options)) {
        good = play_from_menu(playing, keep, recorder, session);
    } else {
        const std::unique_ptr<client::Stage> stage =
            replay ? client::make_replay_stage(*renderer, replay->initial_tape, map_file(),
                                               options.headless)
                   : placed_stage(options, *renderer, keep);
        if (stage == nullptr) {
            return 2;
        }
        start_recording(options, *stage, recorder, session);
        Asked asked;
        good = play(options, *renderer, *stage, window, timer, frame, session, asked);
        if (good && stage->has_diverged()) {
            logging::error(kLog, "the recording did not play as it went: it is of another build, "
                                 "or is not whole");
            good = false;
        }
    }
    if (!good) {
        return 1;
    }

    if (options.screenshot_path != nullptr && !save_frame(*renderer, options.screenshot_path)) {
        logging::error(kLog, "could not save {}", options.screenshot_path);
        return 1;
    }
    logging::info(kLog, "{} frames on {}; a tick took {:.3f} ms on average; {} validation messages",
                  frame, renderer->device_name(), mean_milliseconds(timer),
                  renderer->validation_messages());
    return options.validate && renderer->validation_messages() != 0 ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    fault::watch();
    int result = 1;
    // The file the log goes to, if it goes to one.
    std::string log;
    try {
        const Options options = parse_options(argc, argv);
        if (const std::optional<std::filesystem::path> file = start_log(options)) {
            log = file->string();
        }
        result = run(options);
    } catch (const std::exception& error) {
        logging::error(kLog, "{}", error.what());
    }
    if (result != 0 && !log.empty()) {
        // Whoever started it from a terminal is not left with nothing.
        static_cast<void>(
            std::fprintf(stderr, "ersatsz: stopped on an error: see %s\n", log.c_str()));
    }
    // Closes the window too, which has to outlive the renderer drawing in it.
    SDL_Quit();
    return result;
}
