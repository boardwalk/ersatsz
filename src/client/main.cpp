// The game as a player runs it: a window, input, and a world ticking at a
// fixed rate.
//
//   ersatsz [--scene NAME[:SEED]] [--frames N] [--screenshot FILE.png]
//           [--headless] [--size WxH] [--validate]
//
//   --scene NAME    what to run: world (the default), the game, its land
//                   made from the map of the world in assets/world.map,
//                   looked for from where the game is run; or, left over
//                   from building it, dungeon, one dungeon; made, a dungeon
//                   made by rule, from seed 1 unless given as made:SEED;
//                   land, a made-up stretch of ground to try its shapes on;
//                   or tumble, the physics test scene
//   --bot           let a bot play the dungeon; in the world scene, walk the
//                   player's way from site to site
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
//                   what runs on this machine. Its world is kept in the
//                   folder server of the game's own folder unless told
//                   otherwise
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
//                   --keep - keeps nothing
//   --settings FILE the client's own tuning, read from FILE while the game
//                   runs (src/settings/settings.h): settings.luau in the
//                   game's own folder for the user unless told otherwise, and
//                   none with --headless. --settings - leaves every setting
//                   at its default
//   --replay FILE   play a recording again (see below), in its own copy of
//                   the world as it was kept when it began. Played with the
//                   same options it was recorded with, it shows the same;
//                   with --headless, as fast as it can, with no bot, and
//                   with the settings a window would have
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
//   --start E,S     in the world scene, a new player comes in E km east and
//                   S km south of the middle of the world; one who is kept
//                   comes back where they were
//
// How dungeons are shown, and the land of the world scene, are checked by
// programs of their own: ersatsz-viewcheck and ersatsz-landcheck.
//
// In the dungeon, move with W, A, S and D or the arrow keys and jump with
// space; or use a gamepad's left stick and its bottom face button, with the
// right stick turning the camera. Drag with the right mouse button to turn the
// camera; the wheel moves it in and out. A click of the right mouse button, or
// the right stick clicked in, swings it back behind the character.
//
// Several can play on the one screen, each in a part of it. The first
// player plays with whichever of the keyboard and the gamepads is used
// first. Anyone else joins by pressing Return on the keyboard, or the bottom
// face button of a gamepad, that nobody is playing with, and then chooses a
// character, one there is or a new one; and leaves by holding Backspace, or
// the gamepad's back button, for a second, or by unplugging the gamepad.
//
// F, or a gamepad's top face button, takes the character off the ground to
// fly, through anything, and the same again puts it down where it is. Flying,
// the same keys move it; space or the bottom face button takes it up, and C
// or the right face button down. It goes as far each second as the camera is
// from it, so moving the camera out is how to go faster; and four times that
// with shift or the right trigger held.
//
// R, or a gamepad's back button, takes the character back to where it
// started. The readout at the top left says where it is, in the terms
// --start takes.
//
// F12 saves what is on screen as the next unused screenshots/ersatsz-NNNN.png
// in the game's own folder for the user. Closing the window quits.
//
// Every session played in a window is recorded, to be played again with
// --replay: the newest 20 are kept, in recordings in the game's own folder
// for the user, named by when they began. A recording holds the world as it
// was kept when the session began, and for every frame what came from the
// keyboard, the mouse and gamepads and how many ticks the world went on by:
// nothing else, not the options, the settings or the build. F12 also marks
// the frame in the recording, and says which frame it is; the readout at the
// top left says it too. --replay FILE --frames N --headless --screenshot F draws that
// frame.

#include "client/hosts.h"
#include "client/interface_events.h"
#include "client/reach.h"
#include "client/recording.h"
#include "client/stage.h"
#include "client/type.h"
#include "host/host.h"
#include "interface/host.h"
#include "remote/carry.h"
#include "render/renderer.h"
#include "settings/settings.h"
#include "sim/sim.h"
#include "view/png.h"
#include "world/land.h"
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

constexpr Uint64 kNanosecondsPerSecond = 1'000'000'000;

// Where the interface's scripts are, from the folder the game is run in, as
// the map is.
constexpr const char* kInterfaceFolder = "assets/interface";
// Where the map of the world is, for the scene that is made from it.
constexpr const char* kMap = "assets/world.map";
constexpr Uint64 kTickNanoseconds = kNanosecondsPerSecond / 60;
// With no window, only the last frames are drawn: this many, over which FSR 3
// gathers the picture as it does as a window shows them. At full size its
// jitter goes all the way round in as many.
constexpr Uint64 kFramesGathered = 8;
// After a long stall, catch up by at most this much instead of freezing to replay it all.
constexpr Uint64 kMaxCatchUpNanoseconds = kNanosecondsPerSecond / 4;
// How many recordings of play are kept: the newest.
constexpr std::size_t kRecordingsKept = 20;

const settings::Section kScreen("screen", "How the game is shown in its window.");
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
const settings::Number kLandLevels(kScreen, "land_levels", static_cast<float>(world::kLandLevels),
                                   1.0F, static_cast<float>(world::kMostLandLevels),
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
    std::string scene = "world";
    // Which dungeon the made scene makes.
    std::uint64_t seed = 1;
    // Where the world is kept, if asked.
    std::optional<std::string> keep;
    std::optional<std::string> settings;
    // The recording to play again, if one is asked for.
    std::optional<std::string> replay;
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
    std::optional<client::Listening> serve;
    std::optional<client::Listening> open;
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
        options.serve = client::listening_of(value);
        return options.serve.has_value();
    } else if (name == "--open") {
        options.open = client::listening_of(value);
        return options.open.has_value();
    } else if (name == "--join") {
        options.join = value;
    } else if (name == "--login") {
        options.login = value;
    } else if (name == "--keep") {
        options.keep = value;
    } else if (name == "--settings") {
        options.settings = value;
    } else if (name == "--replay") {
        options.replay = value;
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
        } else if (value != nullptr && parse_valued(name, value, options)) {
            ++i;
        } else {
            std::fprintf(stderr, "ersatsz: unknown option %s\n", argv[i]);
            std::exit(2);
        }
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
    client::Type type;
    std::optional<interface::Host> host;
    interface::Facts facts;
    // How many of the picture's pixels a unit of the window's is.
    float density = 1.0F;
};

struct Asked {
    bool quit = false;
    bool screenshot = false;
};

// Whether the interface, if there is one, takes an event: one the stage
// lets it have.
bool interface_takes(interface::Host* host, const client::Stage& stage, const SDL_Event& event) {
    if (host == nullptr || !stage.interface_may_take(event)) {
        return false;
    }
    const std::optional<interface::Event> given =
        client::interface_event(event, 1.0F / kInterfaceScale.get());
    return given && host->event(*given);
}

// The key the client itself answers, whatever the interface does: F12.
void answer_keys(const SDL_Event& event, Asked& asked) {
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F12) {
        asked.screenshot = true;
    }
}

// The interface, if there is one, has each event before the stage, and the
// stage is given what it leaves (client::StageShare). The events for the
// stage go in `for_stage`, if there is one: none do while a recording is
// played.
Asked handle_events(interface::Host* host, const client::Stage& stage, client::StageShare& shared,
                    std::vector<SDL_Event>* for_stage) {
    Asked asked;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        const bool taken = interface_takes(host, stage, event);
        answer_keys(event, asked);
        if (event.type == SDL_EVENT_QUIT) {
            asked.quit = true;
        }
        // While the right button is held to turn the camera, the mouse is held
        // where it is, hidden, so that it turns as far as it is moved and is
        // not stopped by the edge of the screen.
        if ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
             event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
            event.button.button == SDL_BUTTON_RIGHT && !(taken && event.button.down)) {
            if (SDL_Window* window = SDL_GetWindowFromID(event.button.windowID)) {
                SDL_SetWindowRelativeMouseMode(window, for_stage != nullptr && event.button.down);
            }
        }
        // A gamepad says what it does only once it is opened.
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            SDL_OpenGamepad(event.gdevice.which);
        } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            SDL_CloseGamepad(SDL_GetGamepadFromID(event.gdevice.which));
        }
        const std::optional<SDL_Event> share = shared.of(event, taken);
        if (for_stage != nullptr && share && client::recorded(*share)) {
            for_stage->push_back(*share);
        }
    }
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

// Saves the frame just drawn as the next unused numbered file in the folder
// screenshots in the game's own folder for the user, and says where.
void save_screenshot(render::Renderer& renderer) {
    const std::optional<std::filesystem::path> own = own_folder();
    if (!own) {
        std::fprintf(stderr, "ersatsz: there is no folder of the game's own to save in\n");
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
        if (view::save_png(renderer.read_pixels(), path.c_str())) {
            std::printf("ersatsz: saved %s\n", path.c_str());
        } else {
            std::fprintf(stderr, "ersatsz: could not save %s\n", path.c_str());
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
    stage.tick();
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

// What the interface is told each frame: see assets/interface/main.luau.
interface::Facts interface_facts(const client::Stage& stage, const TickTimer& timer,
                                 const std::optional<Readout>& readout, Uint64 frame) {
    interface::Facts facts = {
        {.name = "frame", .value = static_cast<double>(frame)},
        {.name = "status", .value = stage.status()},
    };
    if (const std::optional<client::Stage::Menu> menu = stage.menu()) {
        facts.push_back({
            .name = "menu",
            .value =
                std::vector<std::string>{
                    menu->told,
                    menu->busy ? "1" : "0",
                    menu->address,
                },
        });
    }
    if (const std::optional<client::Stage::Joining> joining = stage.joining()) {
        facts.push_back({
            .name = "joining",
            .value =
                std::vector<std::string>{
                    joining->device,
                    joining->told,
                    joining->page,
                    joining->busy ? "1" : "0",
                    joining->account,
                    joining->name,
                },
        });
        facts.push_back({.name = "accounts", .value = joining->accounts});
        facts.push_back({.name = "characters", .value = joining->characters});
    }
    if (readout) {
        facts.push_back({.name = "fps", .value = readout->fps});
        facts.push_back({.name = "drawing_ms", .value = readout->drawing_ms});
        facts.push_back({.name = "gpu_ms", .value = readout->gpu_ms});
        facts.push_back({.name = "screen_ms", .value = readout->screen_ms});
        facts.push_back({.name = "tick_ms", .value = mean_milliseconds(timer)});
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

// Whether a bot plays, which it does when asked and with no one at the
// keyboard: that is, with --headless, unless a recording is played.
// How far off the host is made out to be, if it is, in ticks.
std::optional<client::Away> away(const Options& options) {
    if (!options.far) {
        return std::nullopt;
    }
    const auto ticks = [](double milliseconds) {
        return static_cast<int>(
            std::lround(std::max(milliseconds, 0.0) * sim::kTicksPerSecond / 1000.0));
    };
    return client::Away{
        .delay = ticks(options.away[0]),
        .jitter = ticks(options.away[1]),
        .loss = static_cast<float>(std::clamp(options.away[2], 0.0, 100.0) / 100.0),
        .map = kMap,
    };
}

bool bot_plays(const Options& options) {
    return options.bot || (options.headless && !options.replay);
}

// Where the world is kept, if it is: where asked, or in the game's own
// folder for the user, or with --headless nowhere. A host with no window
// keeps its own in the folder server there: what is played on a host for
// others is not what is played alone.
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
    const std::optional<std::filesystem::path> own = own_folder();
    return own && options.serve ? *own / "server" : own;
}

// Where the settings are read from, if they are: where asked, or in the
// game's own folder for the user, or with --headless nowhere unless a
// recording is played.
std::optional<std::filesystem::path> where_set(const Options& options) {
    if (options.settings) {
        if (*options.settings == "-") {
            return std::nullopt;
        }
        return std::filesystem::path(*options.settings);
    }
    if (options.headless && !options.replay) {
        return std::nullopt;
    }
    const std::optional<std::filesystem::path> own = own_folder();
    if (!own) {
        return std::nullopt;
    }
    return *own / "settings.luau";
}

// How the stage's own host is reached.
client::Reaching reaching(const Options& options) {
    return {
        .away = away(options),
        .open = options.open,
        .pace = options.headless,
        .own = where_kept(options),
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
// to ask, which there is with a window, and in a recording, which has what
// they answered.
client::Who who_plays(const Options& options) {
    const bool replayed = options.replay.has_value();
    client::Who who{
        .first = {.login = options.login, .password = {}, .character = options.character},
        .asks = !options.headless || replayed,
        .replayed = replayed,
    };
    if (options.headless && !replayed) {
        who.first.password = read_password;
    }
    return who;
}

// How the world scene is set up, its world kept in `keep` if anywhere.
client::WorldSetup world_setup(const Options& options,
                               const std::optional<std::filesystem::path>& keep) {
    return {
        .who = who_plays(options),
        .map = kMap,
        .keep = keep,
        .how = reaching(options),
        .levels = static_cast<int>(std::lround(kLandLevels.get())),
        .start = world_start(options),
        .level = !options.map_land,
        .steady = options.headless,
        .bot = options.bot,
    };
}

// The host of the scene asked for, for a host with no window: nothing if
// there is no such scene, or it has no host.
std::unique_ptr<host::Host> make_host(const Options& options,
                                      const std::optional<std::filesystem::path>& keep) {
    if (options.scene == "dungeon") {
        return client::level_host(host::first_dungeon_recipe(), options.bot);
    }
    if (options.scene == "made") {
        return client::level_host(host::made_dungeon_recipe(options.seed, world::Cell(4, 8, 4)),
                                  options.bot);
    }
    if (options.scene == "land") {
        return client::level_host(
            host::trial_land_recipe(static_cast<int>(std::lround(kLandLevels.get()))), false);
    }
    return options.scene == "world" ? client::world_host(world_setup(options, keep)) : nullptr;
}

// The host to join, as it was asked for: a machine, and a port after a
// colon if it is not the usual one.
client::JoinSetup join_setup(const Options& options) {
    client::JoinSetup setup{
        .host = {},
        .port = remote::kPort,
        .map = kMap,
        .who = who_plays(options),
        .steady = options.headless,
        .pace = options.headless,
        .own = where_kept(options),
    };
    client::join_at(options.join.value_or(std::string()), remote::kPort, setup);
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
        return client::make_made_stage(renderer, options.seed, world::Cell(4, 8, 4),
                                       bot_plays(options), reaching(options));
    }
    if (options.scene == "land") {
        return client::make_land_stage(renderer, levels, options.headless, reaching(options));
    }
    if (options.scene == "world") {
        return client::make_world_stage(renderer, world_setup(options, keep));
    }
    if (options.scene == "tumble") {
        return client::make_tumble_stage(renderer);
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
        std::fprintf(stderr, "ersatsz: the world could not be begun, with its map at %s\n", kMap);
    } else if (stage == nullptr) {
        std::fprintf(stderr, "ersatsz: there is no scene called %s\n", options.scene.c_str());
    } else if (options.placed) {
        stage->look(static_cast<float>(options.camera[0]), static_cast<float>(options.camera[1]),
                    static_cast<float>(options.camera[2]));
    }
    return stage;
}

SDL_Window* open_window() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        return nullptr;
    }
    return SDL_CreateWindow("ersatsz", 1280, 720,
                            SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN |
                                SDL_WINDOW_HIGH_PIXEL_DENSITY);
}

// When the last frame was, and how much time has passed that the world has
// not yet been advanced through.
struct Clock {
    Uint64 previous = 0;
    Uint64 unsimulated = 0;
};

// The world advances in fixed ticks however long a frame took; what is
// only seen goes on by as long as the frame took. With the events that came,
// the frame to play now: how many ticks are due, how long it has been since
// the last frame, and how far the time left over goes towards the next tick.
client::RecordedFrame due(Clock& clock, std::vector<SDL_Event> events) {
    const Uint64 now = SDL_GetTicksNS();
    const Uint64 passed = SDL_min(now - clock.previous, kMaxCatchUpNanoseconds);
    clock.previous = now;
    clock.unsimulated = SDL_min(clock.unsimulated + passed, kMaxCatchUpNanoseconds);
    const Uint64 ticks = clock.unsimulated / kTickNanoseconds;
    clock.unsimulated -= ticks * kTickNanoseconds;
    return {
        .events = std::move(events),
        .ticks = static_cast<std::uint32_t>(ticks),
        .seconds = static_cast<float>(static_cast<double>(passed) /
                                      static_cast<double>(kNanosecondsPerSecond)),
        .between = static_cast<float>(static_cast<double>(clock.unsimulated) /
                                      static_cast<double>(kTickNanoseconds)),
        .marked = false,
        .requests = {},
    };
}

// Where what happens comes from besides the stage itself: someone playing,
// recorded if `recorder` is; or a recording played again.
struct Session {
    client::Recorder* recorder = nullptr;
    std::filesystem::path recorded_to;
    const client::Recording* replay = nullptr;
};

// What came to the stage for the next frame, and how far to go on: read from
// the recording played, if one is, or nothing if that is over; with no
// window, a tick a frame, drawn as the tick leaves it; and otherwise as the
// clock says.
std::optional<client::RecordedFrame> next_frame(const Options& options, const Session& session,
                                                Clock& clock, Uint64 frame,
                                                std::vector<SDL_Event> events,
                                                std::vector<client::Request> requests) {
    if (session.replay != nullptr) {
        if (frame >= session.replay->frames.size()) {
            return std::nullopt;
        }
        return session.replay->frames[frame];
    }
    if (options.headless) {
        return client::RecordedFrame{
            .events = std::move(events),
            .ticks = 1,
            .seconds = sim::kTickSeconds,
            .between = 1.0F,
            .marked = false,
            .requests = std::move(requests),
        };
    }
    client::RecordedFrame now = due(clock, std::move(events));
    now.requests = std::move(requests);
    return now;
}

// A folder of its own for the world of a recording that is played, kept in
// while it plays and gone after: the world as it was kept when the recording
// began, not as it is kept now, which playing it leaves alone.
class ReplayFolder {
public:
    explicit ReplayFolder(const std::string& world)
        : path_(std::filesystem::temp_directory_path() /
                ("ersatsz-replay-" + std::to_string(std::random_device()()))) {
        std::filesystem::create_directories(path_);
        if (!world.empty() && !host::keep_world(path_, world)) {
            std::fprintf(stderr,
                         "ersatsz: the world the recording began in could not be kept in "
                         "%s to play it\n",
                         path_.string().c_str());
        }
    }
    ~ReplayFolder() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }
    ReplayFolder(const ReplayFolder&) = delete;
    ReplayFolder& operator=(const ReplayFolder&) = delete;
    ReplayFolder(ReplayFolder&&) = delete;
    ReplayFolder& operator=(ReplayFolder&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const {
        return path_;
    }

private:
    std::filesystem::path path_;
};

// The recording asked to be played, if one is, having said what is in it;
// nothing, having said why, if it cannot be read.
bool read_replay(const Options& options, std::optional<client::Recording>& replay) {
    if (!options.replay) {
        return true;
    }
    replay = client::read_recording(*options.replay);
    if (!replay) {
        std::fprintf(stderr, "ersatsz: %s is not a recording that can be read\n",
                     options.replay->c_str());
        return false;
    }
    std::string marks;
    for (std::size_t i = 0; i < replay->frames.size(); ++i) {
        if (replay->frames[i].marked) {
            marks += (marks.empty() ? "; marked at frame " : ", ") + std::to_string(i + 1);
        }
    }
    std::printf("ersatsz: playing %zu frames of %s%s\n", replay->frames.size(),
                options.replay->c_str(), marks.c_str());
    return true;
}

// Draws what the stage shows now, and what goes over it. False, having said
// why, if it could not.
bool draw(render::Renderer& renderer, const client::Stage& stage, Interface& interface) {
    render::Picture picture;
    picture.panes = stage.panes();
    picture.render_scale = kRenderScale.get();
    picture.sharpening = kSharpening.get();
    if (interface.host) {
        interface.host->poll();
        const render::Extent size = renderer.picture_size();
        interface.host->frame(interface.facts, static_cast<float>(size.width),
                              static_cast<float>(size.height),
                              interface.density * kInterfaceScale.get(), picture.overlay);
    }
    client::put_fields(renderer, interface.type.fonts);
    if (!renderer.draw(picture)) {
        std::fprintf(stderr, "ersatsz: %s\n", renderer.error().c_str());
        return false;
    }
    return true;
}

// Waits, if frames are coming faster than max_frame_rate allows, until the
// next may begin; `began` is when the last one did, and becomes when this
// one does.
void hold_to_rate(Uint64& began) {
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

// Gives the stage what came to it for a frame, ticks the world on, and moves
// what is only seen on to the frame.
void step(client::Stage& stage, TickTimer& timer, const client::RecordedFrame& now) {
    for (const SDL_Event& event : now.events) {
        stage.handle(event);
    }
    for (const client::Request& request : now.requests) {
        stage.request(request.what, request.value, request.text);
    }
    for (std::uint32_t i = 0; i < now.ticks; ++i) {
        tick(stage, timer);
    }
    stage.frame(now.seconds, now.between);
}

// Plays the next frame on the stage, counting it in `frame`, and gives back
// what came to the stage for it: nothing once the recording played is over,
// which it says when it first is.
std::optional<client::RecordedFrame> advance(const Options& options, const Session& session,
                                             client::Stage& stage, TickTimer& timer, Clock& clock,
                                             Uint64& frame, bool& over,
                                             std::vector<SDL_Event> events,
                                             std::vector<client::Request> requests) {
    if (over) {
        return std::nullopt;
    }
    std::optional<client::RecordedFrame> now =
        next_frame(options, session, clock, frame, std::move(events), std::move(requests));
    if (!now) {
        std::printf("ersatsz: the recording is over, at frame %" SDL_PRIu64 "\n", frame);
        over = true;
        return std::nullopt;
    }
    step(stage, timer, *now);
    frame += 1;
    return now;
}

// Puts frame number `frame`, just drawn, in the recording being made, if
// one is: marked if a screenshot was asked for, which says so.
void record(const Session& session, const Asked& asked, client::RecordedFrame now, Uint64 frame) {
    if (session.recorder == nullptr) {
        if (asked.screenshot) {
            std::printf("ersatsz: that is frame %" SDL_PRIu64 "\n", frame);
        }
        return;
    }
    now.marked = asked.screenshot;
    // A password is the player's: it is in no recording.
    for (client::Request& request : now.requests) {
        if (request.what == "login_with") {
            request.text.clear();
        }
    }
    session.recorder->frame(now);
    if (now.marked) {
        std::printf("ersatsz: marked frame %" SDL_PRIu64 " of %s\n", frame,
                    session.recorded_to.string().c_str());
    }
}

// What the interface has asked of the stage, in handling the frame's events
// or in drawing the frame before: nothing while a recording is played,
// which has what was asked then.
std::vector<client::Request> requests_of(Interface& interface, const Session& session) {
    std::vector<client::Request> requests;
    if (interface.host && session.replay == nullptr) {
        for (interface::Request& request : interface.host->take_requests()) {
            requests.push_back({
                .what = std::move(request.what),
                .value = request.value,
                .text = std::move(request.text),
            });
        }
    }
    return requests;
}

// Starts the interface: its type, and with a window, or when one is asked
// for, its scripts. False, having said why, if the type cannot be read.
bool start_interface(const Options& options, Interface& interface) {
    if (!client::start_type(interface.type)) {
        std::fprintf(stderr, "ersatsz: the interface's font could not be read\n");
        return false;
    }
    if (!options.headless || options.interface) {
        interface.host.emplace(kInterfaceFolder, options.interface.value_or("main"),
                               interface.type.fonts, interface.type.sans);
    }
    return true;
}

// Tells the interface how things stand, the frames' readout worked out
// again first if it is time to, with a window.
void tell_interface(const Options& options, const client::Stage& stage, const TickTimer& timer,
                    Uint64 frame, FrameTimer& frames, std::optional<Readout>& readout,
                    Interface& interface) {
    if (!options.headless) {
        read_out(frames, readout);
    }
    interface.facts = interface_facts(stage, timer, readout, frame);
}

// Keeps the interface's density that of the screen the window is on, and
// the window taking text when the interface wants it.
void follow_window(SDL_Window* window, Interface& interface) {
    if (window == nullptr) {
        return;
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

// Has the stage draw the edges of triangles as the setting says, now that
// `wires` says whether it does.
void follow_wires(client::Stage& stage, bool& wires) {
    if (kWires.get() != wires) {
        wires = kWires.get();
        stage.show_wires(wires);
    }
}

// Ticks and draws frames until told to stop, the frames asked for are done
// or the recording played is over, counting them in `frame`. A recording
// played in a window stays on its last frame until the window is closed;
// with no window, its last frame is the last drawn. False, and says why, if
// a frame could not be drawn.
bool play(const Options& options, render::Renderer& renderer, client::Stage& stage,
          SDL_Window* window, TickTimer& timer, Uint64& frame, const Session& session, bool& quit) {
    Interface interface;
    if (!start_interface(options, interface)) {
        return false;
    }
    bool wires = kWires.get();
    stage.show_wires(wires);
    Clock clock{.previous = SDL_GetTicksNS(), .unsimulated = 0};
    FrameTimer frames{.since = SDL_GetTicksNS(), .frames = 0, .drawing = 0, .waited = {}};
    std::optional<Readout> readout;
    Uint64 began = SDL_GetTicksNS();
    bool over = false;
    bool running = true;
    client::StageShare shared;
    while (running) {
        settings::poll();
        follow_wires(stage, wires);
        Asked asked;
        std::vector<SDL_Event> events;
        follow_window(window, interface);
        if (!options.headless) {
            hold_to_rate(began);
            asked = handle_events(interface.host ? &*interface.host : nullptr, stage, shared,
                                  session.replay == nullptr ? &events : nullptr);
        }
        const std::optional<client::RecordedFrame> now =
            advance(options, session, stage, timer, clock, frame, over, std::move(events),
                    requests_of(interface, session));
        tell_interface(options, stage, timer, frame, frames, readout, interface);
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
            record(session, asked, *now, frame);
        }
        quit = asked.quit;
        running = !asked.quit && !stage.over() &&
                  (options.frame_limit == 0 || frame < options.frame_limit);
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

// Playing in a window is recorded, with the world as it is kept before the
// stage starts keeping it.
void start_recording(const std::optional<std::filesystem::path>& keep, client::Recorder& recorder,
                     Session& session) {
    const std::optional<std::filesystem::path> own = own_folder();
    if (!own) {
        return;
    }
    const std::filesystem::path path = client::next_recording(*own / "recordings", kRecordingsKept);
    if (recorder.start(path, keep ? host::kept_world(*keep) : std::string())) {
        session.recorder = &recorder;
        session.recorded_to = path;
        std::printf("ersatsz: recording to %s\n", path.string().c_str());
    } else {
        std::fprintf(stderr, "ersatsz: could not record to %s\n", path.string().c_str());
    }
}

// The stage of what was chosen at the menu: the world, alone or with
// others let in, which is recorded; or a host that was joined, which is
// not.
std::unique_ptr<client::Stage> chosen_stage(const Options& options, render::Renderer& renderer,
                                            client::MenuStage& menu,
                                            const std::optional<std::filesystem::path>& keep,
                                            client::Recorder& recorder, Session& session) {
    if (menu.chose() == client::MenuStage::Chose::Join) {
        return menu.take_joined();
    }
    if (!options.headless && session.recorder == nullptr) {
        start_recording(keep, recorder, session);
    }
    client::WorldSetup setup = world_setup(options, keep);
    if (menu.chose() == client::MenuStage::Chose::Host) {
        setup.how.open = menu.where();
    }
    return client::make_world_stage(renderer, setup);
}

// A host with no window, no renderer and nobody playing here: only the
// host, found where it was asked to be. The program's result.
int serve(const Options& options, const client::Listening& where) {
    std::unique_ptr<host::Host> host = make_host(options, where_kept(options));
    if (!host) {
        std::fprintf(stderr, "ersatsz: there is no host for the scene %s\n", options.scene.c_str());
        return 1;
    }
    // Its own keys are kept with its world, if that is kept.
    const std::optional<std::filesystem::path> keep = where_kept(options);
    return client::serve(std::move(host), where,
                         keep ? std::optional(*keep / "host.key") : std::nullopt);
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
                                               client::Recorder& recorder, Session& session,
                                               bool& good) {
    const std::unique_ptr<client::MenuStage> menu =
        client::make_menu_stage(playing.renderer, join_setup(playing.options));
    std::unique_ptr<client::Stage> stage;
    while (!stage) {
        // The menu is never recorded: what is typed there is the player's.
        const Session at_menu{.recorder = nullptr, .recorded_to = {}, .replay = session.replay};
        bool quit = false;
        good = play(playing.options, playing.renderer, *menu, playing.window, playing.timer,
                    playing.frame, at_menu, quit);
        if (!good || quit || menu->chose() == client::MenuStage::Chose::Quit ||
            menu->chose() == client::MenuStage::Chose::Nothing) {
            return nullptr;
        }
        stage = chosen_stage(playing.options, playing.renderer, *menu, keep, recorder, session);
        if (!stage) {
            menu->came_to_nothing("That could not be begun: where the game was started says why.");
        }
    }
    return stage;
}

// The menu, and then what is chosen there; and the menu again once that is
// over, as it is when nobody joins it after all. False if a frame could
// not be drawn.
bool play_from_menu(const Playing& playing, const std::optional<std::filesystem::path>& keep,
                    client::Recorder& recorder, Session& session) {
    bool good = true;
    bool again = true;
    while (good && again) {
        const std::unique_ptr<client::Stage> stage =
            stage_from_menu(playing, keep, recorder, session, good);
        if (!stage) {
            break;
        }
        bool quit = false;
        good = play(playing.options, playing.renderer, *stage, playing.window, playing.timer,
                    playing.frame, session, quit);
        again = !quit && stage->over();
        // What is played next is recorded by itself.
        session.recorder = nullptr;
    }
    return good;
}

int run(const Options& options) {
    std::optional<client::Recording> replay;
    if (!read_replay(options, replay)) {
        return 1;
    }
    settings::load(where_set(options));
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
            std::fprintf(stderr, "ersatsz: could not open a window: %s\n", SDL_GetError());
            return 1;
        }
        render_options.window = describe(window);
    }

    std::string error;
    const std::unique_ptr<render::Renderer> renderer =
        render::Renderer::create(render_options, error);
    if (renderer == nullptr) {
        std::fprintf(stderr, "ersatsz: %s\n", error.c_str());
        return 1;
    }
    // A recording played keeps its world in a folder of its own.
    std::optional<ReplayFolder> replay_folder;
    std::optional<std::filesystem::path> keep = where_kept(options);
    client::Recorder recorder;
    Session session;
    if (replay) {
        replay_folder.emplace(replay->world);
        keep = replay_folder->path();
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
    bool quit = false;
    if (begins_with_menu(options)) {
        good = play_from_menu(playing, keep, recorder, session);
    } else {
        // A session on someone else's host is not recorded: there would be
        // no playing it again without them.
        if (!replay && !options.headless && !options.join) {
            start_recording(keep, recorder, session);
        }
        const std::unique_ptr<client::Stage> stage = placed_stage(options, *renderer, keep);
        if (stage == nullptr) {
            return 2;
        }
        good = play(options, *renderer, *stage, window, timer, frame, session, quit);
    }
    if (!good) {
        return 1;
    }

    if (options.screenshot_path != nullptr &&
        !view::save_png(renderer->read_pixels(), options.screenshot_path)) {
        std::fprintf(stderr, "ersatsz: could not save %s\n", options.screenshot_path);
        return 1;
    }
    std::printf("ersatsz: %" SDL_PRIu64 " frames on %s; a tick took %.3f ms on average"
                "; %" SDL_PRIu64 " validation messages\n",
                frame, renderer->device_name().c_str(), mean_milliseconds(timer),
                renderer->validation_messages());
    if (window != nullptr) {
        SDL_DestroyWindow(window);
    }
    return options.validate && renderer->validation_messages() != 0 ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    int result = 1;
    try {
        result = run(parse_options(argc, argv));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz: %s\n", error.what());
    }
    SDL_Quit();
    return result;
}
