// The game as a player runs it: a window, input, and a world ticking at a
// fixed rate.
//
//   ersatsz [--scene NAME] [--bot] [--frames N] [--screenshot FILE.png]
//           [--headless] [--size WxH] [--validate] [--gpu NAME] [--block N]
//
//   --scene NAME    what to run: world (the default), the game, its land
//                   made from the map of the world; or, left over from
//                   building it, dungeon, one dungeon; made, a dungeon made
//                   by rule from a seed; land, a made-up stretch of ground
//                   to try its shapes on; or tumble, the physics test scene
//   --seed N        which dungeon the made scene makes: 1 unless told
//                   otherwise
//   --shape E,F,S   the envelope the made scene's dungeon is made in: E
//                   columns of 20 m eastwards, F floors of 4 m, S columns
//                   southwards. 4,8,4 unless told otherwise; 2,5,1 at least,
//                   and 31 floors at most
//   --map FILE      the map the world is made from: assets/world.map unless
//                   told otherwise, looked for from where the game is run
//   --block N       in the land, make the ground of blocks N cells on a side:
//                   2, 4 (the default) or 8
//   --levels N      in the land, draw the ground in N sizes of block, the
//                   first reaching 384 m and each after it twice as far as
//                   the one before: 11 (the default) reaches 393 km, and each
//                   one fewer half as far; 12 at most
//   --bot           let a bot play the dungeon; in the world scene, walk the
//                   player's way from site to site
//   --player N      in the world scene, play as player N: 1 unless told
//                   otherwise. A new player comes into the world somewhere
//                   chosen from their number; the first where the scene
//                   usually starts
//   --map-land      in the world scene, the land as the map makes it, hills,
//                   cliffs and sea, and not level everywhere, as it is unless
//                   asked: the land is for the game to be put on, and is
//                   kept out of the game's way until it is made for it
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
//   --wires         draw the edges of every triangle over the picture
//   --interface S   draw the interface from the script S.luau in
//                   assets/interface, not main.luau; with --headless, draw
//                   one, which otherwise is not drawn. text_sample draws a
//                   sheet of text, to see and check how text is drawn
//   --validate      have Vulkan's validation layers check every call, and
//                   fail if they report anything
//   --gpu NAME      use the graphics device whose name contains NAME
//   --camera Y,P,D  put the camera Y radians round, P radians above the
//                   horizon and D metres from what it looks at with the
//                   character standing still, for a picture; it stays
//                   turned so, not settling in behind, until it is turned
//   --start E,S     in the world scene, a new player comes in E km east and
//                   S km south of the middle of the world; one who is kept
//                   comes back where they were
//   --viewcheck N   draw N pictures of each dungeon from cameras put anywhere,
//                   check each against the rule for how dungeons are shown,
//                   and exit: 0 if all were right
//   --landcheck     check that the land of the world scene is drawn as one
//                   surface with no gaps in it, at every size of block, and
//                   exit: 0 if it is. Draws nothing
//
// In the dungeon, move with W, A, S and D or the arrow keys and jump with
// space; or use a gamepad's left stick and its bottom face button, with the
// right stick turning the camera. Drag with the right mouse button to turn the
// camera; the wheel moves it in and out. A click of the right mouse button, or
// the right stick clicked in, swings it back behind the character.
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
// F3 draws the edges of every triangle over the picture, to show how the
// world is made, and F3 again stops; --wires starts that way.
//
// F12 saves what is on screen as the next unused screenshots/ersatsz-NNNN.png
// under the folder the client was started from. Together the options let the
// client be checked without anyone at the keyboard.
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

#include "client/interface_events.h"
#include "client/land_check.h"
#include "client/png.h"
#include "client/recording.h"
#include "client/stage.h"
#include "client/type.h"
#include "client/view_check.h"
#include "interface/host.h"
#include "render/renderer.h"
#include "settings/settings.h"
#include "sim/sim.h"
#include "world/land.h"
#include "world/position.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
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
const settings::Section kInterfaceSection("interface", "The interface drawn over the game.");
const settings::Number kInterfaceScale(kInterfaceSection, "scale", 1.0F, 0.5F, 3.0F,
                                       "how big the interface is drawn, beside the size the\n"
                                       "screen asks for");

struct Options {
    Uint64 frame_limit = 0; // zero means run until the window is closed
    const char* screenshot_path = nullptr;
    // If not zero, check this many pictures of each dungeon against the rule
    // for how dungeons are shown, and do nothing else.
    std::uint64_t view_checks = 0;
    // Whether to check the drawn land of the world scene for gaps, and do
    // nothing else.
    bool land_check = false;
    bool headless = false;
    bool validate = false;
    // The interface's script to start from, if one was asked for.
    std::optional<std::string> interface;
    // Whether the edges of the world's triangles are drawn over it.
    bool wires = false;
    bool bot = false;
    // Whether the world scene's land is as the map makes it, not level.
    bool map_land = false;
    std::string scene = "world";
    // Which dungeon the made scene makes, and in an envelope of how many
    // columns eastwards, floors, and columns southwards.
    std::uint64_t seed = 1;
    std::array<double, 3> shape{4.0, 8.0, 4.0};
    // Who plays the world scene, and where the world is kept, if asked.
    std::uint64_t player = 1;
    std::optional<std::string> keep;
    std::optional<std::string> settings;
    // The recording to play again, if one is asked for.
    std::optional<std::string> replay;
    // Where the map of the world is, for the scene that is made from it.
    std::string map = "assets/world.map";
    int block = 4;
    int levels = 11;
    std::string gpu;
    render::Extent size{.width = 1280, .height = 720};
    // Where the camera is put, if anywhere is asked for: how far round, how
    // far above the horizon, and how far off.
    bool placed = false;
    std::array<double, 3> camera{};
    // Where the world scene starts, if anywhere is asked for: kilometres
    // east and south of the middle of the world.
    bool started = false;
    std::array<double, 2> start{};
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
        options.scene = value;
    } else if (name == "--camera") {
        options.placed = parse_numbers(value, options.camera);
        return options.placed;
    } else if (name == "--start") {
        options.started = parse_numbers(value, options.start);
        return options.started;
    } else if (name == "--map") {
        options.map = value;
    } else if (name == "--screenshot") {
        options.screenshot_path = value;
    } else if (name == "--gpu") {
        options.gpu = value;
    } else if (name == "--size") {
        return parse_size(value, options.size);
    } else if (name == "--block") {
        // Sizes of block that go into 4 m.
        const long cells = std::strtol(value, nullptr, 10);
        options.block = cells == 2 || cells == 8 ? static_cast<int>(cells) : 4;
    } else if (name == "--levels") {
        options.levels = static_cast<int>(
            std::clamp(std::strtol(value, nullptr, 10), 1L, long{world::kMostLandLevels}));
    } else if (name == "--seed") {
        options.seed = std::strtoull(value, nullptr, 10);
    } else if (name == "--player") {
        options.player = std::max<std::uint64_t>(std::strtoull(value, nullptr, 10), 1);
    } else if (name == "--keep") {
        options.keep = value;
    } else if (name == "--settings") {
        options.settings = value;
    } else if (name == "--replay") {
        options.replay = value;
    } else if (name == "--interface") {
        options.interface = value;
    } else if (name == "--shape") {
        return parse_numbers(value, options.shape);
    } else if (name == "--frames") {
        options.frame_limit = std::strtoull(value, nullptr, 10);
    } else if (name == "--viewcheck") {
        options.view_checks = std::strtoull(value, nullptr, 10);
        options.headless = true;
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
        if (name == "--landcheck") {
            options.land_check = true;
        } else if (name == "--wires") {
            options.wires = true;
        } else if (name == "--headless") {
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

// Whether the interface, if there is one, takes an event.
bool interface_takes(interface::Host* host, const SDL_Event& event) {
    if (host == nullptr) {
        return false;
    }
    const std::optional<interface::Event> given =
        client::interface_event(event, 1.0F / kInterfaceScale.get());
    return given && host->event(*given);
}

// The keys the client itself answers, whatever the interface does: F12 and
// F3; and Escape, if the interface does not take it, which quits.
void answer_keys(const SDL_Event& event, bool taken, client::Stage& stage, bool& wires,
                 Asked& asked) {
    if (event.type != SDL_EVENT_KEY_DOWN || event.key.repeat) {
        return;
    }
    if (event.key.key == SDLK_ESCAPE && !taken) {
        asked.quit = true;
    }
    if (event.key.key == SDLK_F12) {
        asked.screenshot = true;
    }
    if (event.key.key == SDLK_F3) {
        wires = !wires;
        stage.show_wires(wires);
    }
}

// `wires` is whether the edges of triangles are being drawn, which F3 changes.
// The interface, if there is one, has each event before the stage, and the
// stage is given what it leaves (client::stage_share). The events for the
// stage go in `for_stage`, if there is one: none do while a recording is
// played.
Asked handle_events(client::Stage& stage, bool& wires, interface::Host* host,
                    std::vector<SDL_Event>* for_stage) {
    Asked asked;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        const bool taken = interface_takes(host, event);
        answer_keys(event, taken, stage, wires, asked);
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
        const std::optional<SDL_Event> share = client::stage_share(event, taken);
        if (for_stage != nullptr && share && client::recorded(*share)) {
            for_stage->push_back(*share);
        }
    }
    return asked;
}

// Saves the frame just drawn as the next unused numbered file in the folder
// screenshots, and says where.
void save_screenshot(render::Renderer& renderer) {
    const std::filesystem::path folder = "screenshots";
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
        if (client::save_png(renderer.read_pixels(), path.c_str())) {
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

// Whether a bot plays, which it does when asked and with no one at the
// keyboard: that is, with --headless, unless a recording is played.
bool bot_plays(const Options& options) {
    return options.bot || (options.headless && !options.replay);
}

// Where the world is kept, if it is: where asked, or in the game's own
// folder for the user, or with --headless nowhere.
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

// The stage asked for, its world kept in `keep` if anywhere.
std::unique_ptr<client::Stage> make_stage(const Options& options, render::Renderer& renderer,
                                          const std::optional<std::filesystem::path>& keep) {
    if (options.scene == "dungeon") {
        return client::make_dungeon_stage(renderer, bot_plays(options));
    }
    if (options.scene == "made") {
        const auto whole = [](double count) {
            return static_cast<std::int32_t>(std::clamp(count, 0.0, 64.0));
        };
        return client::make_made_stage(
            renderer, options.seed,
            world::Cell(whole(options.shape[0]), whole(options.shape[1]), whole(options.shape[2])),
            bot_plays(options));
    }
    if (options.scene == "land") {
        return client::make_land_stage(renderer, options.block, options.levels, options.headless);
    }
    if (options.scene == "world") {
        return client::make_world_stage(renderer, {
                                                      .map = options.map,
                                                      .level = !options.map_land,
                                                      .block = options.block,
                                                      .levels = options.levels,
                                                      .steady = options.headless,
                                                      .player = options.player,
                                                      .start = world_start(options),
                                                      .keep = keep,
                                                      .bot = options.bot,
                                                  });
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
    if (stage == nullptr && options.scene == "world") {
        std::fprintf(stderr, "ersatsz: there is no map of the world at %s\n", options.map.c_str());
    } else if (stage == nullptr && options.scene == "made") {
        std::fprintf(stderr, "ersatsz: that shape is too small for a dungeon, or too high\n");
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
                                                std::vector<SDL_Event> events) {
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
        };
    }
    return due(clock, std::move(events));
}

// A folder of its own for the world of a recording that is played, kept in
// while it plays and gone after: the world as it was kept when the recording
// began, not as it is kept now, which playing it leaves alone.
class ReplayFolder {
public:
    explicit ReplayFolder(const std::vector<client::KeptFile>& kept)
        : path_(std::filesystem::temp_directory_path() /
                ("ersatsz-replay-" + std::to_string(std::random_device()()))) {
        std::filesystem::create_directories(path_);
        for (const client::KeptFile& file : kept) {
            std::ofstream(path_ / file.name, std::ios::binary) << file.text;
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
    render::Scene scene = stage.scene();
    scene.render_scale = kRenderScale.get();
    scene.sharpening = kSharpening.get();
    if (interface.host) {
        interface.host->poll();
        const render::Extent picture = renderer.picture_size();
        interface.host->frame(interface.facts, static_cast<float>(picture.width),
                              static_cast<float>(picture.height),
                              interface.density * kInterfaceScale.get(), scene.overlay);
    }
    client::put_fields(renderer, interface.type.fonts);
    if (!renderer.draw(scene)) {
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
                                             std::vector<SDL_Event> events) {
    if (over) {
        return std::nullopt;
    }
    std::optional<client::RecordedFrame> now =
        next_frame(options, session, clock, frame, std::move(events));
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
    session.recorder->frame(now);
    if (now.marked) {
        std::printf("ersatsz: marked frame %" SDL_PRIu64 " of %s\n", frame,
                    session.recorded_to.string().c_str());
    }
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

// Ticks and draws frames until told to stop, the frames asked for are done
// or the recording played is over, counting them in `frame`. A recording
// played in a window stays on its last frame until the window is closed;
// with no window, its last frame is the last drawn. False, and says why, if
// a frame could not be drawn.
bool play(const Options& options, render::Renderer& renderer, client::Stage& stage,
          SDL_Window* window, TickTimer& timer, Uint64& frame, const Session& session) {
    Interface interface;
    if (!start_interface(options, interface)) {
        return false;
    }
    bool wires = options.wires;
    Clock clock{.previous = SDL_GetTicksNS(), .unsimulated = 0};
    FrameTimer frames{.since = SDL_GetTicksNS(), .frames = 0, .drawing = 0, .waited = {}};
    std::optional<Readout> readout;
    Uint64 began = SDL_GetTicksNS();
    bool over = false;
    bool running = true;
    while (running) {
        settings::poll();
        Asked asked;
        std::vector<SDL_Event> events;
        follow_window(window, interface);
        if (!options.headless) {
            hold_to_rate(began);
            asked = handle_events(stage, wires, interface.host ? &*interface.host : nullptr,
                                  session.replay == nullptr ? &events : nullptr);
        }
        const std::optional<client::RecordedFrame> now =
            advance(options, session, stage, timer, clock, frame, over, std::move(events));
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
        running = !asked.quit && (options.frame_limit == 0 || frame < options.frame_limit);
    }
    return true;
}

int run(const Options& options) {
    std::optional<client::Recording> replay;
    if (!read_replay(options, replay)) {
        return 1;
    }
    settings::load(where_set(options));
    SDL_Window* window = nullptr;
    render::Options render_options;
    render_options.validation = options.validate;
    render_options.device = options.gpu;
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
    if (options.view_checks != 0) {
        const bool right = client::check_views(*renderer, options.view_checks);
        const bool clean = !options.validate || renderer->validation_messages() == 0;
        return right && clean ? 0 : 1;
    }
    // A recording played keeps its world in a folder of its own. Playing in
    // a window is recorded, with the world as it is kept before the stage
    // starts keeping it.
    std::optional<ReplayFolder> replay_folder;
    std::optional<std::filesystem::path> keep = where_kept(options);
    client::Recorder recorder;
    Session session;
    if (replay) {
        replay_folder.emplace(replay->kept);
        keep = replay_folder->path();
        session.replay = &*replay;
    } else if (const std::optional<std::filesystem::path> own = own_folder();
               own && !options.headless) {
        const std::filesystem::path path =
            client::next_recording(*own / "recordings", kRecordingsKept);
        if (recorder.start(path,
                           keep ? client::kept_files(*keep) : std::vector<client::KeptFile>())) {
            session.recorder = &recorder;
            session.recorded_to = path;
            std::printf("ersatsz: recording to %s\n", path.string().c_str());
        } else {
            std::fprintf(stderr, "ersatsz: could not record to %s\n", path.string().c_str());
        }
    }
    const std::unique_ptr<client::Stage> stage = placed_stage(options, *renderer, keep);
    if (stage == nullptr) {
        return 2;
    }

    stage->show_wires(options.wires);

    TickTimer timer;
    Uint64 frame = 0;
    if (!play(options, *renderer, *stage, window, timer, frame, session)) {
        return 1;
    }

    if (options.screenshot_path != nullptr &&
        !client::save_png(renderer->read_pixels(), options.screenshot_path)) {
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
        const Options options = parse_options(argc, argv);
        if (options.land_check) {
            // Nothing is drawn for this, so there is nothing to open.
            const bool right = client::check_world_land(options.map.c_str(), world_start(options),
                                                        options.block, options.levels);
            return right ? 0 : 1;
        }
        result = run(options);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz: %s\n", error.what());
    }
    SDL_Quit();
    return result;
}
