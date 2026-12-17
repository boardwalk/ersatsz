// The game as a player runs it: a window, input, and a world ticking at a
// fixed rate.
//
//   ersatsz [--scene NAME] [--bot] [--frames N] [--screenshot FILE.png]
//           [--headless] [--size WxH] [--validate] [--gpu NAME] [--block N]
//
//   --scene NAME    what to run: dungeon (the default); made, a dungeon made
//                   by rule from a seed; land, a made-up stretch of ground
//                   to try its shapes on; world, the land of the map of the
//                   world; or tumble, the physics test scene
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
//   --frames N      exit after N frames
//   --screenshot F  save the last frame as a PNG
//   --headless      no window: one tick for every frame, so the same frame
//                   number always shows the same thing, and only the last
//                   frame is drawn, off screen, so that the ticks go as fast
//                   as they can. With no one at the keyboard, the bot plays.
//   --size WxH      the size of the picture when there is no window
//   --wires         draw the edges of every triangle over the picture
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
// started. The window's title says where it is, in the terms --start takes.
//
// F3 draws the edges of every triangle over the picture, to show how the
// world is made, and F3 again stops; --wires starts that way.
//
// F12 saves what is on screen as the next unused screenshots/ersatsz-NNNN.png
// under the folder the client was started from. Together the options let the
// client be checked without anyone at the keyboard.

#include "client/land_check.h"
#include "client/png.h"
#include "client/stage.h"
#include "client/view_check.h"
#include "render/renderer.h"
#include "settings/settings.h"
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
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace {

constexpr Uint64 kNanosecondsPerSecond = 1'000'000'000;
constexpr Uint64 kTickNanoseconds = kNanosecondsPerSecond / 60;
// After a long stall, catch up by at most this much instead of freezing to replay it all.
constexpr Uint64 kMaxCatchUpNanoseconds = kNanosecondsPerSecond / 4;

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
    // Whether the edges of the world's triangles are drawn over it.
    bool wires = false;
    bool bot = false;
    // Whether the world scene's land is as the map makes it, not level.
    bool map_land = false;
    std::string scene = "dungeon";
    // Which dungeon the made scene makes, and in an envelope of how many
    // columns eastwards, floors, and columns southwards.
    std::uint64_t seed = 1;
    std::array<double, 3> shape{4.0, 8.0, 4.0};
    // Who plays the world scene, and where the world is kept, if asked.
    std::uint64_t player = 1;
    std::optional<std::string> keep;
    std::optional<std::string> settings;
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
    return described;
}

// False once the player has asked to quit.
// What the person at the window has asked for besides playing.
struct Asked {
    bool quit = false;
    bool screenshot = false;
};

// `wires` is whether the edges of triangles are being drawn, which F3 changes.
Asked handle_events(client::Stage& stage, bool& wires) {
    Asked asked;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT ||
            (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)) {
            asked.quit = true;
        }
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F12 && !event.key.repeat) {
            asked.screenshot = true;
        }
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F3 && !event.key.repeat) {
            wires = !wires;
            stage.show_wires(wires);
        }
        // While the right button is held to turn the camera, the mouse is held
        // where it is, hidden, so that it turns as far as it is moved and is
        // not stopped by the edge of the screen.
        if ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
             event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
            event.button.button == SDL_BUTTON_RIGHT) {
            if (SDL_Window* window = SDL_GetWindowFromID(event.button.windowID)) {
                SDL_SetWindowRelativeMouseMode(window, event.button.down);
            }
        }
        stage.handle(event);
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

// Puts where things stand in the window's title, six times a second.
void show_status(SDL_Window* window, const client::Stage& stage, const TickTimer& timer,
                 Uint64 frame) {
    if (frame % 10 != 0) {
        return;
    }
    const std::string title = "ersatsz: " + stage.status() + "; a tick takes " +
                              std::to_string(mean_milliseconds(timer)).substr(0, 5) + " ms";
    SDL_SetWindowTitle(window, title.c_str());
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
// game's own folder for the user, or with --headless nowhere.
std::optional<std::filesystem::path> where_set(const Options& options) {
    if (options.settings) {
        if (*options.settings == "-") {
            return std::nullopt;
        }
        return std::filesystem::path(*options.settings);
    }
    if (options.headless) {
        return std::nullopt;
    }
    const std::optional<std::filesystem::path> own = own_folder();
    if (!own) {
        return std::nullopt;
    }
    return *own / "settings.luau";
}

std::unique_ptr<client::Stage> make_stage(const Options& options, render::Renderer& renderer) {
    if (options.scene == "dungeon") {
        return client::make_dungeon_stage(renderer, options.bot || options.headless);
    }
    if (options.scene == "made") {
        const auto whole = [](double count) {
            return static_cast<std::int32_t>(std::clamp(count, 0.0, 64.0));
        };
        return client::make_made_stage(
            renderer, options.seed,
            world::Cell(whole(options.shape[0]), whole(options.shape[1]), whole(options.shape[2])),
            options.bot || options.headless);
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
                                                      .keep = where_kept(options),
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
std::unique_ptr<client::Stage> placed_stage(const Options& options, render::Renderer& renderer) {
    std::unique_ptr<client::Stage> stage = make_stage(options, renderer);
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

// The world advances in fixed ticks however long a frame took.
void catch_up(client::Stage& stage, TickTimer& timer, Clock& clock) {
    const Uint64 now = SDL_GetTicksNS();
    clock.unsimulated = SDL_min(clock.unsimulated + (now - clock.previous), kMaxCatchUpNanoseconds);
    clock.previous = now;
    while (clock.unsimulated >= kTickNanoseconds) {
        tick(stage, timer);
        clock.unsimulated -= kTickNanoseconds;
    }
}

// Ticks and draws frames until told to stop or the frames asked for are
// done, counting them in `frame`. False, and says why, if a frame could not
// be drawn.
bool play(const Options& options, render::Renderer& renderer, client::Stage& stage,
          SDL_Window* window, TickTimer& timer, Uint64& frame) {
    bool wires = options.wires;
    Clock clock{.previous = SDL_GetTicksNS(), .unsimulated = 0};
    bool running = true;
    while (running) {
        settings::poll();
        Asked asked;
        if (options.headless) {
            tick(stage, timer);
        } else {
            asked = handle_events(stage, wires);
            catch_up(stage, timer, clock);
            show_status(window, stage, timer, frame);
        }

        // With no window, only the last frame is wanted.
        const bool last = options.frame_limit != 0 && frame + 1 == options.frame_limit;
        if ((!options.headless || last) && !renderer.draw(stage.scene())) {
            std::fprintf(stderr, "ersatsz: %s\n", renderer.error().c_str());
            return false;
        }
        if (asked.screenshot) {
            save_screenshot(renderer);
        }
        frame += 1;
        running = !asked.quit && (options.frame_limit == 0 || frame < options.frame_limit);
    }
    return true;
}

int run(const Options& options) {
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
    const std::unique_ptr<client::Stage> stage = placed_stage(options, *renderer);
    if (stage == nullptr) {
        return 2;
    }

    stage->show_wires(options.wires);

    TickTimer timer;
    Uint64 frame = 0;
    if (!play(options, *renderer, *stage, window, timer, frame)) {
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
