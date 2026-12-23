// The game client: starts the program, opens the window, and runs the frame
// loop. The options and default controls are in docs/running.md.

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
#include "session/transport.h"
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
// FSR 3 gathers the picture over several frames, so a headless run draws the
// last few. Its jitter pattern repeats after this many at full size.
constexpr Uint64 kHeadlessFramesDrawn = 8;
// After a long stall, catch up by at most this much.
constexpr Uint64 kMaxCatchUpNanoseconds = kNanosecondsPerSecond / 4;
constexpr std::size_t kMaxRecordings = 20;
constexpr std::size_t kMaxLogs = 20;

const settings::Section kScreen("screen", "How the game is shown.");
// A borderless window at the desktop's size, or a separate space on a Mac.
const settings::Boolean kFullscreen(kScreen, "fullscreen", true,
                                    "fill the screen; false for a window");
const settings::Number kMaxFrameRate(kScreen, "max_frame_rate", 0.0F, 0.0F, 1000.0F,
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
const settings::Boolean kHdr(kScreen, "hdr", true,
                             "send the screen HDR where the desktop has HDR on for it;\n"
                             "false for 8-bit sRGB always");
const settings::Number kLandLevels(kScreen, "land_levels", static_cast<float>(land::kLandLevels),
                                   1.0F, static_cast<float>(land::kMostLandLevels),
                                   "how far the land is drawn, in sizes of block: the first\n"
                                   "reaches 384 m and each after it twice as far, so 11\n"
                                   "reaches 393 km and each one fewer half as far",
                                   settings::Reload::AtStart);
const settings::Boolean kWireframe(kScreen, "wires", false,
                                   "draw the edges of every triangle over the picture, to show\n"
                                   "how the world is made");
const settings::Section kInterfaceSection("interface", "The interface drawn over the game.");
const settings::Number kInterfaceScale(kInterfaceSection, "scale", 1.0F, 0.5F, 3.0F,
                                       "how big the interface is drawn, beside the size the\n"
                                       "screen asks for");
// Drawn by the interface's main.luau.
const settings::Boolean kReadout(kInterfaceSection, "readout", false,
                                 "show how things stand at the top left: frames a second, how\n"
                                 "long a frame takes to draw and a tick to run, and where the\n"
                                 "character is");

struct Options {
    Uint64 max_frames = 0; // zero means run until the window is closed
    const char* screenshot_path = nullptr;
    bool headless = false;
    bool validate = false;
    std::optional<std::string> interface;
    bool bot = false;
    bool map_land = false;
    bool open_map = false;
    std::string scene = "world";
    // For the "made" scene.
    std::uint64_t seed = 1;
    std::optional<std::string> save_folder;
    std::optional<std::string> settings;
    std::optional<std::string> bindings;
    std::optional<std::string> replay;
    std::optional<std::string> record;
    std::optional<std::string> log;
    render::Extent size{.width = 1280, .height = 720};
    // Yaw, pitch and distance.
    bool has_camera = false;
    std::array<double, 3> camera{};
    // In kilometres east and south of the middle of the world.
    bool has_start = false;
    // Milliseconds of delay, milliseconds of jitter, and percentage lost.
    bool has_lag = false;
    // Without a scene, the game starts at the menu.
    bool scene_given = false;
    std::array<double, 2> start{};
    std::array<double, 3> lag{};
    std::optional<client::ListenAddress> serve;
    std::optional<client::ListenAddress> open;
    std::optional<std::string> join;
    std::optional<std::string> login;
    std::optional<std::string> character;
};

// Reads numbers separated by commas. Returns false unless `text` has exactly
// as many as `numbers`.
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

// Reads a size such as 1280x720.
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

// Returns false if the option is unknown or its value is invalid.
bool parse_option_with_value(std::string_view name, const char* value, Options& options) {
    if (name == "--scene") {
        options.scene_given = true;
        // A seed may follow the name, as in made:7.
        const std::string_view scene = value;
        const std::size_t colon = scene.find(':');
        options.scene = scene.substr(0, colon);
        if (colon != std::string_view::npos) {
            char* end = nullptr;
            options.seed = std::strtoull(value + colon + 1, &end, 10);
            return end != value + colon + 1 && *end == '\0';
        }
    } else if (name == "--camera") {
        options.has_camera = parse_numbers(value, options.camera);
        return options.has_camera;
    } else if (name == "--start") {
        options.has_start = parse_numbers(value, options.start);
        return options.has_start;
    } else if (name == "--away") {
        options.has_lag = parse_numbers(value, options.lag);
        return options.has_lag;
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
        options.save_folder = value;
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
        options.max_frames = std::strtoull(value, nullptr, 10);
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
        } else if (value != nullptr && parse_option_with_value(name, value, options)) {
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

// Lets the renderer use the window without depending on SDL.
render::Window describe_window(SDL_Window* window) {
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
    described.get_size = [window]() -> render::Extent {
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(window, &width, &height);
        return {
            .width = static_cast<std::uint32_t>(width),
            .height = static_cast<std::uint32_t>(height),
        };
    };
    described.get_hdr = [window]() -> render::Hdr {
        const SDL_PropertiesID properties = SDL_GetWindowProperties(window);
        if (!kHdr.get() ||
            !SDL_GetBooleanProperty(properties, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false)) {
            return {};
        }
        return {
            .enabled = true,
            .white = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 0.0F),
            .headroom = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 0.0F),
        };
    };
    return described;
}

// The interface, and what it needs each frame.
struct Interface {
    client::ClientFonts fonts;
    std::optional<interface::Host> host;
    interface::Facts facts;
    // Pixels per window unit.
    float density = 1.0F;
};

struct WindowRequests {
    bool quit = false;
    // Return to the menu.
    bool leave = false;
    bool screenshot = false;
    // The window moved to another screen, or its refresh rate changed.
    bool display_changed = false;
    // Asked for by the player, and changed by the system.
    bool toggle_fullscreen = false;
    bool fullscreen_changed = false;
};

// While a text field has focus, keys that type do nothing else.
bool is_typing(const interface::Host* host, const SDL_Event& event) {
    return host != nullptr && host->is_text_wanted() &&
           (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
           event.key.key >= SDLK_SPACE && (event.key.key & SDLK_SCANCODE_MASK) == 0 &&
           event.key.key != SDLK_DELETE;
}

// The window's own bindings, such as full screen and screenshots. Each device
// is tracked apart, so that held keys on one do not affect another.
class WindowControls {
public:
    // Returns whether the event was for the window.
    bool handle_event(interface::Host* host, const client::Stage& stage, const SDL_Event& event,
                      WindowRequests& requests) {
        const std::optional<bindings::Device> from = bindings::get_device(event);
        if (!from) {
            return false;
        }
        DeviceState& state = devices_[*from];
        state.last_event = event;
        const bool taken = handle_presses(host, stage, state, state.player.handle(event), requests);
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            devices_.erase(*from);
        }
        return taken;
    }

    // Handles presses that need the button to be held for a while.
    void update(interface::Host* host, const client::Stage& stage, WindowRequests& requests) {
        for (auto& [number, device] : devices_) {
            handle_presses(host, stage, device, device.player.update_holds(SDL_GetTicksNS()),
                           requests);
            device.player.finish_tick();
        }
    }

private:
    struct DeviceState {
        DeviceState() {
            player.set_layers({
                &client::kWorldLayer,
                &client::kMapLayer,
                &client::kInventoryLayer,
                &client::kWindowLayer,
            });
        }

        bindings::Player player;
        SDL_Event last_event{};
    };

    static bool handle_presses(interface::Host* host, const client::Stage& stage,
                               const DeviceState& device,
                               const std::vector<bindings::Press>& presses,
                               WindowRequests& requests) {
        bool used = false;
        for (const bindings::Press& press : presses) {
            if (press.count == 0 || is_typing(host, device.last_event)) {
                continue;
            }
            if (press.action == &client::kTakeScreenshot) {
                requests.screenshot = true;
                used = true;
            } else if (press.action == &client::kToggleFullscreen) {
                requests.toggle_fullscreen = true;
                used = true;
            } else if ((press.action == &client::kShowMenu ||
                        press.action == &client::kCloseInventory) &&
                       host != nullptr && stage.can_interface_take(device.last_event)) {
                used = host->handle_event(
                           {.kind = "action", .name = press.action->get_key(), .text = ""}) ||
                       used;
            }
        }
        return used;
    }

    std::map<bindings::Device, DeviceState> devices_;
};

// Returns whether the interface used the event.
bool send_to_interface(interface::Host* host, const client::Stage& stage, const SDL_Event& event) {
    if (host == nullptr || !stage.can_interface_take(event)) {
        return false;
    }
    const std::optional<interface::Event> given =
        client::convert_event(event, 1.0F / kInterfaceScale.get());
    return given && host->handle_event(*given);
}

// Offers each event to the bindings editor, the window and the interface, and
// adds the rest to `stage_events`, which is null in a replay.
WindowRequests handle_events(interface::Host* host, const client::Stage& stage,
                             WindowControls& controls, bindings::Editor& editor,
                             client::StageEventFilter& stage_filter,
                             std::vector<SDL_Event>* stage_events) {
    ZoneScopedN("events");
    WindowRequests requests;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        const bool used =
            editor.handle(event) || (!controls.handle_event(host, stage, event, requests) &&
                                     send_to_interface(host, stage, event));
        if (event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED ||
            event.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED) {
            requests.display_changed = true;
        }
        if (event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
            event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) {
            requests.fullscreen_changed = true;
        }
        if (event.type == SDL_EVENT_QUIT) {
            requests.quit = true;
        }
        // A gamepad sends nothing until it is opened.
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            SDL_OpenGamepad(event.gdevice.which);
        } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            SDL_CloseGamepad(SDL_GetGamepadFromID(event.gdevice.which));
        }
        const std::optional<SDL_Event> kept = stage_filter.filter(event, used);
        if (stage_events != nullptr && kept) {
            stage_events->push_back(*kept);
        }
    }
    editor.update(SDL_GetTicksNS());
    controls.update(host, stage, requests);
    return requests;
}

// Creates the folder if needed. On Linux it is ~/.local/share/ersatsz.
std::optional<std::filesystem::path> get_user_folder() {
    char* folder = SDL_GetPrefPath("", "ersatsz");
    if (folder == nullptr) {
        return std::nullopt;
    }
    std::filesystem::path path(folder);
    SDL_free(folder);
    return path;
}

std::string get_map_path() {
    return assets::find("world.map").string();
}

bool save_frame(render::Renderer& renderer, const char* path) {
    const render::Image frame = renderer.read_pixels();
    return image::save_png(frame.size.width, frame.size.height, frame.rgba, image::Layout::Rgba,
                           path);
}

// Saves to the next free screenshots/ersatsz-NNNN.png in the user's folder.
void save_screenshot(render::Renderer& renderer) {
    ZoneScopedN("screenshot");
    const std::optional<std::filesystem::path> user_folder = get_user_folder();
    if (!user_folder) {
        logging::log_error(kLog, "could not find the user's folder to save in");
        return;
    }
    const std::filesystem::path screenshots = *user_folder / "screenshots";
    std::error_code error;
    std::filesystem::create_directories(screenshots, error);
    for (int number = 1; number < 10000; ++number) {
        std::string digits = std::to_string(number);
        digits.insert(0, 4 - std::min<std::size_t>(digits.size(), 4), '0');
        const std::filesystem::path file = screenshots / ("ersatsz-" + digits + ".png");
        if (std::filesystem::exists(file, error)) {
            continue;
        }
        const std::string path = std::filesystem::absolute(file, error).string();
        if (save_frame(renderer, path.c_str())) {
            logging::log_info(kLog, "saved {}", path);
        } else {
            logging::log_error(kLog, "could not save {}", path);
        }
        return;
    }
}

struct TickTimer {
    Uint64 nanoseconds = 0;
    Uint64 ticks = 0;
};

double get_mean_milliseconds(const TickTimer& timer) {
    if (timer.ticks == 0) {
        return 0.0;
    }
    return static_cast<double>(timer.nanoseconds) / 1e6 / static_cast<double>(timer.ticks);
}

void run_timed_tick(client::Stage& stage, TickTimer& timer) {
    const Uint64 start = SDL_GetTicksNS();
    stage.run_tick();
    timer.nanoseconds += SDL_GetTicksNS() - start;
    timer.ticks += 1;
}

// Totals since the readout was last updated.
struct FrameTimer {
    Uint64 start = 0;
    Uint64 frames = 0;
    Uint64 drawing = 0;
    render::WaitTimes waited;
};

// Averages over kReadoutEvery.
struct Readout {
    double fps = 0.0;
    double drawing_ms = 0.0;
    double gpu_ms = 0.0;
    double screen_ms = 0.0;
};

constexpr Uint64 kReadoutEvery = kNanosecondsPerSecond / 2;

void update_readout(FrameTimer& frames, std::optional<Readout>& readout) {
    const Uint64 time = SDL_GetTicksNS();
    if (time - frames.start < kReadoutEvery || frames.frames == 0) {
        return;
    }
    const auto count = static_cast<double>(frames.frames);
    const auto milliseconds = [&](Uint64 nanoseconds) {
        return static_cast<double>(nanoseconds) / 1e6 / count;
    };
    readout = Readout{
        .fps = count * 1e9 / static_cast<double>(time - frames.start),
        .drawing_ms = milliseconds(frames.drawing),
        .gpu_ms = milliseconds(frames.waited.gpu),
        .screen_ms = milliseconds(frames.waited.screen),
    };
    frames = {.start = time, .frames = 0, .drawing = 0, .waited = {}};
}

interface::Facts gather_facts(const client::Stage& stage, const TickTimer& timer,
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
            .tick_ms = get_mean_milliseconds(timer),
        };
    }
    return facts;
}

std::optional<world::Cell> get_world_start(const Options& options) {
    if (!options.has_start) {
        return std::nullopt;
    }
    const auto cells = [](double kilometres) {
        return static_cast<std::int32_t>(std::lround(kilometres * 1000.0 * world::kCellsPerMetre));
    };
    return world::Cell(cells(options.start[0]), 0, cells(options.start[1]));
}

std::optional<client::SimulatedLag> get_simulated_lag(const Options& options) {
    if (!options.has_lag) {
        return std::nullopt;
    }
    const auto ticks = [](double milliseconds) {
        return static_cast<int>(
            std::lround(std::max(milliseconds, 0.0) * sim::kTicksPerSecond / 1000.0));
    };
    return client::SimulatedLag{
        .delay = ticks(options.lag[0]),
        .jitter = ticks(options.lag[1]),
        .loss = static_cast<float>(std::clamp(options.lag[2], 0.0, 100.0) / 100.0),
        .map = get_map_path(),
    };
}

bool has_bot(const Options& options) {
    return options.bot || options.headless;
}

// Windowed sessions are always recorded.
bool should_record(const Options& options) {
    return (!options.headless || options.record) && !options.replay;
}

// Returns nothing if the world is not to be saved.
std::optional<std::filesystem::path> get_save_folder(const Options& options) {
    if (options.save_folder) {
        if (*options.save_folder == "-") {
            return std::nullopt;
        }
        return std::filesystem::path(*options.save_folder);
    }
    if (options.headless) {
        return std::nullopt;
    }
    return get_user_folder();
}

// `path` is the one given at startup, if any. A headless run uses none by
// default, except in a replay.
std::optional<std::filesystem::path> get_config_path(const Options& options,
                                                     const std::optional<std::string>& path,
                                                     const char* default_name) {
    if (path) {
        if (*path == "-") {
            return std::nullopt;
        }
        return std::filesystem::path(*path);
    }
    if (options.headless && !options.replay) {
        return std::nullopt;
    }
    const std::optional<std::filesystem::path> user_folder = get_user_folder();
    if (!user_folder) {
        return std::nullopt;
    }
    return *user_folder / default_name;
}

client::HostOptions make_host_options(const Options& options) {
    return {
        .lag = get_simulated_lag(options),
        .listen = options.open,
        .keep_time = options.headless,
        .record = should_record(options),
        .user_folder = get_save_folder(options),
    };
}

// Without a window, the password comes from standard input.
std::optional<std::string> read_password() {
    std::string password;
    return std::getline(std::cin, password) && !password.empty() ? std::optional(password)
                                                                 : std::nullopt;
}

client::PlayerSetup make_player_setup(const Options& options) {
    client::PlayerSetup players{
        .first = {.account = options.login, .password = {}, .character = options.character},
        .can_ask = !options.headless,
    };
    if (options.headless) {
        players.first.password = read_password;
    }
    return players;
}

client::WorldSetup make_world_setup(const Options& options,
                                    const std::optional<std::filesystem::path>& save_folder) {
    return {
        .players = make_player_setup(options),
        .map = get_map_path(),
        .save_folder = save_folder,
        .host = make_host_options(options),
        .levels = static_cast<int>(std::lround(kLandLevels.get())),
        .start = get_world_start(options),
        .flat = !options.map_land,
        .deterministic = options.headless,
    };
}

// Returns nothing if there is no such scene.
std::unique_ptr<session::Server>
create_host(const Options& options, const std::optional<std::filesystem::path>& save_folder) {
    if (options.scene == "dungeon") {
        return client::create_level_host(game::make_first_dungeon_recipe(), options.bot);
    }
    if (options.scene == "made") {
        return client::create_level_host(
            game::make_generated_dungeon_recipe(options.seed, world::Cell(4, 8, 4)), options.bot);
    }
    if (options.scene == "land") {
        return client::create_level_host(
            game::make_trial_land_recipe(static_cast<int>(std::lround(kLandLevels.get()))), false);
    }
    return options.scene == "world"
               ? client::create_world_host(make_world_setup(options, save_folder))
               : nullptr;
}

client::JoinSetup make_join_setup(const Options& options) {
    client::JoinSetup setup{
        .host = {},
        .port = session::kPort,
        .map = get_map_path(),
        .players = make_player_setup(options),
        .deterministic = options.headless,
        .keep_time = options.headless,
        .record = should_record(options),
        .user_folder = get_save_folder(options),
    };
    client::parse_join_address(options.join.value_or(std::string()), session::kPort, setup);
    return setup;
}

std::unique_ptr<client::Stage>
create_stage(const Options& options, render::Renderer& renderer,
             const std::optional<std::filesystem::path>& save_folder) {
    if (options.join) {
        return client::make_joined_stage(renderer, make_join_setup(options));
    }
    if (options.scene == "dungeon") {
        return client::make_dungeon_stage(renderer, has_bot(options), make_host_options(options));
    }
    const int levels = static_cast<int>(std::lround(kLandLevels.get()));
    if (options.scene == "made") {
        // 4 columns east, 8 floors, and 4 columns south.
        return client::make_generated_stage(renderer, options.seed, world::Cell(4, 8, 4),
                                            has_bot(options), make_host_options(options));
    }
    if (options.scene == "land") {
        return client::make_land_stage(renderer, levels, options.headless,
                                       make_host_options(options));
    }
    if (options.scene == "world") {
        return client::make_world_stage(renderer, make_world_setup(options, save_folder));
    }
    return nullptr;
}

// On failure, logs the reason and returns nothing.
std::unique_ptr<client::Stage>
create_configured_stage(const Options& options, render::Renderer& renderer,
                        const std::optional<std::filesystem::path>& save_folder) {
    std::unique_ptr<client::Stage> stage = create_stage(options, renderer, save_folder);
    if (stage == nullptr && options.join) {
        // Already logged.
    } else if (stage == nullptr && options.scene == "world") {
        logging::log_error(kLog, "could not start the world");
    } else if (stage == nullptr) {
        logging::log_error(kLog, "there is no scene called {}", options.scene);
    } else {
        if (options.has_camera) {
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
    if (const char* library = render::find_vulkan_library()) {
        SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, library);
    }
    // The size when not full screen.
    return SDL_CreateWindow("ersatsz", 1280, 720,
                            SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN |
                                SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                (kFullscreen.get() ? SDL_WINDOW_FULLSCREEN : 0));
}

// `unsimulated` is the time not yet covered by a tick.
struct Clock {
    Uint64 previous = 0;
    Uint64 unsimulated = 0;
};

struct Frame {
    std::uint32_t ticks = 0;
    float seconds = 0.0F;
    float tick_fraction = 1.0F;
    std::vector<SDL_Event> events;
    std::vector<interface::Request> requests;
    const client::RecordedFrame* recorded = nullptr;
};

// Returns the ticks that are due, and how far the time left over reaches into
// the next one.
Frame advance_clock(Clock& clock) {
    const Uint64 now = SDL_GetTicksNS();
    const Uint64 elapsed = SDL_min(now - clock.previous, kMaxCatchUpNanoseconds);
    clock.previous = now;
    clock.unsimulated = SDL_min(clock.unsimulated + elapsed, kMaxCatchUpNanoseconds);
    const Uint64 ticks = clock.unsimulated / kTickNanoseconds;
    clock.unsimulated -= ticks * kTickNanoseconds;
    return {
        .ticks = static_cast<std::uint32_t>(ticks),
        .seconds = static_cast<float>(static_cast<double>(elapsed) /
                                      static_cast<double>(kNanosecondsPerSecond)),
        .tick_fraction = static_cast<float>(static_cast<double>(clock.unsimulated) /
                                            static_cast<double>(kTickNanoseconds)),
        .events = {},
        .requests = {},
        .recorded = nullptr,
    };
}

// `recorder` is null if the session is not recorded, and `replay` unless it is
// one.
struct Session {
    client::Recorder* recorder = nullptr;
    std::filesystem::path recording_path;
    const client::Recording* replay = nullptr;
    bool from_menu = false;
};

// Returns nothing at the end of a replay.
std::optional<Frame> prepare_frame(const Options& options, const Session& session, Clock& clock,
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
            .tick_fraction = recorded.tick_fraction,
            .events = {},
            .requests = {},
            .recorded = &recorded,
        };
    }
    // A headless run has exactly one tick per frame.
    Frame now = advance_clock(clock);
    if (options.headless) {
        now.ticks = 1;
        now.seconds = sim::kTickSeconds;
        now.tick_fraction = 1.0F;
    }
    now.events = std::move(events);
    now.requests = std::move(requests);
    return now;
}

// Returns false if there is a recording to play but it cannot be read.
bool read_replay(const Options& options, std::optional<client::Recording>& replay) {
    if (!options.replay) {
        return true;
    }
    replay = client::read_recording(*options.replay);
    if (!replay) {
        logging::log_error(kLog, "could not read the recording {}", *options.replay);
        return false;
    }
    std::string marks;
    for (std::size_t i = 0; i < replay->frames.size(); ++i) {
        if (replay->frames[i].marked) {
            marks += (marks.empty() ? "; marked at frame " : ", ") + std::to_string(i + 1);
        }
    }
    logging::log_info(kLog, "playing {} frames of {}{}", replay->frames.size(), *options.replay,
                      marks);
    return true;
}

// Logs the reason and returns false on failure.
bool draw_frame(render::Renderer& renderer, const client::Stage& stage, Interface& interface) {
    ZoneScopedN("drawing");
    render::Picture picture;
    picture.panes = stage.get_panes();
    picture.render_scale = kRenderScale.get();
    picture.sharpening = kSharpening.get();
    if (interface.host) {
        ZoneScopedN("interface");
        interface.host->poll();
        const render::Extent size = renderer.get_picture_size();
        interface.host->draw(interface.facts, static_cast<float>(size.width),
                             static_cast<float>(size.height),
                             interface.density * kInterfaceScale.get(), picture.overlay);
    }
    client::upload_glyphs(renderer, interface.fonts.fonts);
    if (!renderer.draw(picture)) {
        logging::log_error(kLog, "{}", renderer.get_error());
        return false;
    }
    return true;
}

// Enforces max_frame_rate, and returns how long it waited in nanoseconds.
// `began` is when the last frame started, and is updated.
Uint64 wait_for_frame_rate(Uint64& began) {
    const Uint64 start = SDL_GetTicksNS();
    const float max_rate = kMaxFrameRate.get();
    if (max_rate > 0.0F) {
        const auto gap = static_cast<Uint64>(static_cast<double>(kNanosecondsPerSecond) /
                                             static_cast<double>(max_rate));
        const Uint64 elapsed = SDL_GetTicksNS() - began;
        if (elapsed < gap) {
            SDL_DelayPrecise(gap - elapsed);
        }
    }
    began = SDL_GetTicksNS();
    return began - start;
}

bool draw_timed_frame(render::Renderer& renderer, const client::Stage& stage, Interface& interface,
                      FrameTimer& frames) {
    const Uint64 start = SDL_GetTicksNS();
    const bool drew = draw_frame(renderer, stage, interface);
    frames.drawing += SDL_GetTicksNS() - start;
    const render::WaitTimes waited = renderer.get_wait_times();
    frames.waited.gpu += waited.gpu;
    frames.waited.screen += waited.screen;
    frames.frames += 1;
    return drew;
}

// In milliseconds, or 0 if unknown.
double get_display_period(SDL_Window* window) {
    if (window == nullptr) {
        return 0.0;
    }
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    return mode != nullptr && mode->refresh_rate > 0.0F
               ? 1000.0 / static_cast<double>(mode->refresh_rate)
               : 0.0;
}

// In milliseconds.
double get_frame_period(double display_period) {
    const float max_rate = kMaxFrameRate.get();
    return max_rate > 0.0F ? std::max(display_period, 1000.0 / static_cast<double>(max_rate))
                           : display_period;
}

double convert_to_milliseconds(Uint64 nanoseconds) {
    return static_cast<double>(nanoseconds) / 1e6;
}

// Tells work/work.h how much of each frame is spare. Does nothing without a
// window.
struct FrameMeasure {
    SDL_Window* window = nullptr;
    double display_period = 0.0;
    Uint64 frame_start = 0;
};

FrameMeasure start_measuring(SDL_Window* window) {
    work::set_paced(window != nullptr);
    return {
        .window = window,
        .display_period = get_display_period(window),
        .frame_start = SDL_GetTicksNS(),
    };
}

// `held` is how long the frame rate limit waited, and `ticked` how long the
// ticks took. Both in nanoseconds.
void measure_frame(FrameMeasure& measure, const render::Renderer& renderer,
                   const WindowRequests& requests, Uint64 frame, Uint64 held, Uint64 ticked) {
    ZoneScopedN("measuring");
    if (measure.window == nullptr) {
        return;
    }
    if (requests.display_changed) {
        measure.display_period = get_display_period(measure.window);
    }
    const Uint64 ended = SDL_GetTicksNS();
    const render::WaitTimes waited = renderer.get_wait_times();
    work::finish_frame({
        .number = frame,
        .length = convert_to_milliseconds(ended - measure.frame_start),
        .waiting = convert_to_milliseconds(held + waited.gpu + waited.screen),
        .ticks = convert_to_milliseconds(ticked),
        .period = get_frame_period(measure.display_period),
    });
    measure.frame_start = ended;
}

void run_frame(client::Stage& stage, TickTimer& timer, const Frame& now) {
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
        run_timed_tick(stage, timer);
    }
    stage.update_frame(now.seconds, now.tick_fraction);
}

// Returns nothing once a replay is over.
std::optional<Frame> play_next_frame(const Options& options, const Session& session,
                                     client::Stage& stage, TickTimer& timer, Clock& clock,
                                     Uint64& frame, bool& over, std::vector<SDL_Event> events,
                                     std::vector<interface::Request> requests) {
    ZoneScopedN("ticks");
    if (over) {
        return std::nullopt;
    }
    std::optional<Frame> now =
        prepare_frame(options, session, clock, frame, std::move(events), std::move(requests));
    if (!now) {
        logging::log_info(kLog, "the recording ended at frame {}", frame);
        over = true;
        return std::nullopt;
    }
    run_frame(stage, timer, *now);
    frame += 1;
    return now;
}

// A screenshot also marks its frame in the recording.
void add_to_recording(const Session& session, const WindowRequests& requests, const Frame& played,
                      client::Stage& stage, Uint64 frame) {
    ZoneScopedN("recording");
    if (session.recorder == nullptr) {
        if (requests.screenshot) {
            logging::log_info(kLog, "this is frame {}", frame);
        }
        return;
    }
    const client::RecordedFrame recorded{
        .ticks = played.ticks,
        .seconds = played.seconds,
        .tick_fraction = played.tick_fraction,
        .marked = requests.screenshot,
        .tape = stage.take_tape().value_or(std::string()),
    };
    session.recorder->add_frame(recorded);
    // Counted from the start of the recording, so without any frames of the
    // menu.
    if (recorded.marked) {
        logging::log_info(kLog, "marked frame {} of {}", session.recorder->get_frame_count(),
                          session.recording_path.string());
    }
}

// Takes out the requests to quit or to return to the menu.
void take_program_requests(std::vector<interface::Request>& requests,
                           WindowRequests& program_requests) {
    std::erase_if(requests, [&](const interface::Request& each) {
        const bool quit = std::holds_alternative<interface::Quit>(each);
        const bool leave = std::holds_alternative<interface::MainMenu>(each);
        program_requests.quit = program_requests.quit || quit;
        program_requests.leave = program_requests.leave || leave;
        return quit || leave;
    });
}

// Returns the requests meant for the stage. Input is ignored in a replay.
std::vector<interface::Request> take_stage_requests(Interface& interface, bindings::Editor& editor,
                                                    const Session& session,
                                                    WindowRequests& leaving) {
    if (!interface.host) {
        return {};
    }
    std::vector<interface::Request> requests = interface.host->take_requests();
    take_program_requests(requests, leaving);
    std::erase_if(requests, [&](const interface::Request& asked) {
        return editor.handle_request(asked, SDL_GetTicksNS());
    });
    if (session.replay != nullptr) {
        requests.clear();
    }
    return requests;
}

// A headless run draws no interface unless one was asked for.
bool start_interface(const Options& options, Interface& interface) {
    if (!client::load_fonts(interface.fonts)) {
        logging::log_error(kLog, "could not read the interface's font");
        return false;
    }
    if (!options.headless || options.interface) {
        interface.host.emplace(assets::find("interface"), options.interface.value_or("main"),
                               interface.fonts.fonts, interface.fonts.sans);
    }
    return true;
}

void update_facts(const Options& options, const client::Stage& stage, const TickTimer& timer,
                  Uint64 frame, FrameTimer& frames, std::optional<Readout>& readout,
                  const bindings::Editor& editor, const Session& session, Interface& interface) {
    ZoneScopedN("telling the interface");
    if (!options.headless) {
        update_readout(frames, readout);
    }
    interface.facts = gather_facts(stage, timer, readout, frame);
    interface.facts.may_leave = session.from_menu;
    interface.facts.controls = editor.describe_controls(SDL_GetTicksNS());
}

// Updates the pixel density, text input and mouse capture.
void update_window(SDL_Window* window, const client::Stage& stage, Interface& interface) {
    if (window == nullptr) {
        return;
    }
    if (stage.is_capturing_mouse() != SDL_GetWindowRelativeMouseMode(window)) {
        SDL_SetWindowRelativeMouseMode(window, stage.is_capturing_mouse());
    }
    const float density = SDL_GetWindowPixelDensity(window);
    interface.density = density > 0.0F ? density : 1.0F;
    const bool wanted = interface.host && interface.host->is_text_wanted();
    if (wanted != SDL_TextInputActive(window)) {
        if (wanted) {
            SDL_StartTextInput(window);
        } else {
            SDL_StopTextInput(window);
        }
    }
}

bool is_fullscreen(SDL_Window* window) {
    return window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

// Saves the setting too.
void set_fullscreen(bool on) {
    if (on == kFullscreen.get()) {
        return;
    }
    if (const std::optional<std::string> error = settings::set(kFullscreen, {on}, true)) {
        logging::log_warning(kLog, "could not save screen.fullscreen: {}", *error);
    }
}

// Applies the setting to the window, or the other way round if the system
// changed the window. `filling` is the last known state.
void update_fullscreen(SDL_Window* window, const WindowRequests& requests, bool& fullscreen) {
    if (window == nullptr) {
        return;
    }
    if (requests.fullscreen_changed) {
        fullscreen = is_fullscreen(window);
        set_fullscreen(fullscreen);
    }
    if (requests.toggle_fullscreen) {
        set_fullscreen(!kFullscreen.get());
    }
    if (kFullscreen.get() != fullscreen) {
        fullscreen = kFullscreen.get();
        if (!SDL_SetWindowFullscreen(window, fullscreen)) {
            logging::log_warning(kLog, "the window could not {} the screen: {}",
                                 fullscreen ? "fill" : "stop filling", SDL_GetError());
        }
    }
}

void update_wireframe(client::Stage& stage, bool& wires) {
    if (kWireframe.get() != wires) {
        wires = kWireframe.get();
        stage.show_wireframe(wires);
    }
}

// Runs frames until something ends the session. A replay in a window stays on
// its last frame. Returns false if drawing fails.
bool play_stage(const Options& options, render::Renderer& renderer, client::Stage& stage,
                SDL_Window* window, TickTimer& timer, Uint64& frame, const Session& session,
                WindowRequests& window_requests) {
    Interface interface;
    if (!start_interface(options, interface)) {
        return false;
    }
    bool wires = kWireframe.get();
    stage.show_wireframe(wires);
    bool fullscreen = is_fullscreen(window);
    Clock clock{.previous = SDL_GetTicksNS(), .unsimulated = 0};
    FrameTimer frames{.start = SDL_GetTicksNS(), .frames = 0, .drawing = 0, .waited = {}};
    std::optional<Readout> readout;
    Uint64 began = SDL_GetTicksNS();
    bool replay_over = false;
    bool running = true;
    client::StageEventFilter stage_filter;
    WindowControls controls;
    bindings::Editor editor(
        {&client::kWorldLayer, &client::kMapLayer, &client::kInventoryLayer, &client::kWindowLayer},
        client::kWindowLayer, client::kShowMenu);
    // Work spread over frames uses the time each frame leaves spare.
    FrameMeasure measure = start_measuring(options.headless ? nullptr : window);
    while (running) {
        settings::poll();
        settings::poll(bindings::kBindings);
        update_wireframe(stage, wires);
        window_requests = {};
        std::vector<SDL_Event> events;
        update_window(window, stage, interface);
        Uint64 held = 0;
        if (!options.headless) {
            held = wait_for_frame_rate(began);
            window_requests =
                handle_events(interface.host ? &*interface.host : nullptr, stage, controls, editor,
                              stage_filter, session.replay == nullptr ? &events : nullptr);
        }
        update_fullscreen(window, window_requests, fullscreen);
        std::vector<interface::Request> requests =
            take_stage_requests(interface, editor, session, window_requests);
        const Uint64 ticked = timer.nanoseconds;
        const std::optional<Frame> now =
            play_next_frame(options, session, stage, timer, clock, frame, replay_over,
                            std::move(events), std::move(requests));
        update_facts(options, stage, timer, frame, frames, readout, editor, session, interface);
        if (replay_over && options.headless) {
            return draw_frame(renderer, stage, interface);
        }

        const bool last =
            options.max_frames != 0 && frame + kHeadlessFramesDrawn > options.max_frames;
        if ((!options.headless || last) && !draw_timed_frame(renderer, stage, interface, frames)) {
            return false;
        }
        if (window_requests.screenshot) {
            save_screenshot(renderer);
        }
        if (now) {
            add_to_recording(session, window_requests, *now, stage, frame);
        }
        measure_frame(measure, renderer, window_requests, frame, held, timer.nanoseconds - ticked);
        running = !window_requests.quit && !window_requests.leave && !stage.is_finished() &&
                  (options.max_frames == 0 || frame < options.max_frames);
        FrameMark;
    }
    return true;
}

bool should_show_menu(const Options& options) {
    if (options.scene == "menu") {
        return true;
    }
    return !options.headless && !options.scene_given && !options.replay && !options.join &&
           !options.open && !options.bot && !options.has_lag;
}

// Records to the given path, or a new file in the user's folder.
void start_recording(const Options& options, client::Stage& stage, client::Recorder& recorder,
                     Session& session) {
    session.recorder = nullptr;
    const std::optional<std::string> initial_tape = stage.take_tape();
    const std::optional<std::filesystem::path> user_folder = get_user_folder();
    if (!initial_tape || (!options.record && !user_folder)) {
        return;
    }
    const std::filesystem::path path =
        options.record
            ? std::filesystem::path(*options.record)
            : client::prepare_dated_path(*user_folder / "recordings", ".rec", kMaxRecordings);
    if (recorder.start(path, *initial_tape)) {
        session.recorder = &recorder;
        session.recording_path = path;
        logging::log_info(kLog, "recording to {}", path.string());
    } else {
        logging::log_error(kLog, "could not record to {}", path.string());
    }
}

// `already_open` is set if another process has the saved world open.
std::unique_ptr<client::Stage>
create_chosen_stage(const Options& options, render::Renderer& renderer, client::MenuStage& menu,
                    const std::optional<std::filesystem::path>& keep, bool& taken) {
    if (menu.get_choice() == client::MenuStage::Choice::Join) {
        return menu.take_joined();
    }
    client::WorldSetup setup = make_world_setup(options, keep);
    if (menu.get_choice() == client::MenuStage::Choice::Host) {
        setup.host.listen = menu.get_listen_address();
    }
    return client::make_world_stage(renderer, setup, &taken);
}

// Returns the exit code.
int run_server(const Options& options, const client::ListenAddress& address) {
    std::unique_ptr<session::Server> host = create_host(options, get_save_folder(options));
    if (!host) {
        logging::log_error(kLog, "could not start the scene {}", options.scene);
        return 1;
    }
    // The keys stay with the world, since saved passwords depend on them.
    const std::optional<std::filesystem::path> save_folder = get_save_folder(options);
    return client::run_server(std::move(host), address,
                              save_folder ? std::optional(*save_folder / "identity.key")
                                          : std::nullopt);
}

struct PlayContext {
    const Options& options;
    render::Renderer& renderer;
    SDL_Window* window;
    TickTimer& timer;
    Uint64& frame;
};

// Shows the menu until a choice works out. Returns nothing if the player
// quits. `good` is false if drawing failed.
std::unique_ptr<client::Stage>
choose_stage_from_menu(const PlayContext& context,
                       const std::optional<std::filesystem::path>& save_folder,
                       const Session& session, bool& good) {
    const std::unique_ptr<client::MenuStage> menu =
        client::make_menu_stage(context.renderer, make_join_setup(context.options));
    std::unique_ptr<client::Stage> stage;
    while (!stage) {
        // The menu is not recorded.
        WindowRequests requests;
        good = play_stage(context.options, context.renderer, *menu, context.window, context.timer,
                          context.frame, session, requests);
        if (!good || requests.quit || menu->get_choice() == client::MenuStage::Choice::Nothing) {
            return nullptr;
        }
        bool already_open = false;
        stage = create_chosen_stage(context.options, context.renderer, *menu, save_folder,
                                    already_open);
        if (!stage) {
            menu->show_error(already_open ? "This world is already open."
                                          : "Could not start the world. See the log for details.");
        }
    }
    return stage;
}

// Returns to the menu whenever a session ends.
bool play_from_menu(const PlayContext& context,
                    const std::optional<std::filesystem::path>& save_folder,
                    client::Recorder& recorder, Session& session) {
    session.from_menu = true;
    bool good = true;
    bool return_to_menu = true;
    while (good && return_to_menu) {
        session.recorder = nullptr;
        const std::unique_ptr<client::Stage> stage =
            choose_stage_from_menu(context, save_folder, session, good);
        if (!stage) {
            break;
        }
        start_recording(context.options, *stage, recorder, session);
        WindowRequests requests;
        good = play_stage(context.options, context.renderer, *stage, context.window, context.timer,
                          context.frame, session, requests);
        return_to_menu = !requests.quit && (requests.leave || stage->is_finished());
    }
    return good;
}

// Returns the log file, or nothing if the log goes to the terminal.
std::optional<std::filesystem::path> start_log(const Options& options) {
    std::optional<std::filesystem::path> file;
    if (options.log) {
        if (*options.log != "-") {
            file = *options.log;
        }
    } else if (!options.headless) {
        if (const std::optional<std::filesystem::path> user_folder = get_user_folder()) {
            file = client::prepare_dated_path(*user_folder / "logs", ".log", kMaxLogs);
        }
    }
    if (file && !logging::write_to_file(*file)) {
        logging::log_error(kLog, "could not write the log to {}", file->string());
        file.reset();
    }
    // Log lines are timed from the start, so record when that was.
    SDL_Time now = 0;
    SDL_DateTime when{};
    if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &when, true)) {
        logging::log_info(kLog, "started {:04}-{:02}-{:02} at {:02}:{:02}:{:02}, build {}",
                          when.year, when.month, when.day, when.hour, when.minute, when.second,
                          session::kBuild);
    }
    return file;
}

int run(const Options& options) {
    std::optional<client::Recording> replay;
    if (!read_replay(options, replay)) {
        return 1;
    }
    settings::load(get_config_path(options, options.settings, "settings.luau"));
    settings::load(get_config_path(options, options.bindings, "bindings.luau"),
                   bindings::kBindings);
    // Download any assets that are missing.
    if (!fetch::update_cache()) {
        return 1;
    }
    if (options.serve) {
        return run_server(options, *options.serve);
    }
    SDL_Window* window = nullptr;
    render::Options render_options;
    render_options.validation = options.validate;
    render_options.size = options.size;
    if (!options.headless) {
        window = open_window();
        if (window == nullptr) {
            logging::log_error(kLog, "could not open a window: {}", SDL_GetError());
            return 1;
        }
        render_options.window = describe_window(window);
    }

    std::string error;
    const std::unique_ptr<render::Renderer> renderer =
        render::Renderer::create(render_options, error);
    if (renderer == nullptr) {
        logging::log_error(kLog, "{}", error);
        return 1;
    }
    const std::optional<std::filesystem::path> save_folder = get_save_folder(options);
    client::Recorder recorder;
    Session session;
    if (replay) {
        session.replay = &*replay;
    }
    TickTimer timer;
    Uint64 frame = 0;
    const PlayContext context{
        .options = options,
        .renderer = *renderer,
        .window = window,
        .timer = timer,
        .frame = frame,
    };
    bool good = true;
    if (should_show_menu(options)) {
        good = play_from_menu(context, save_folder, recorder, session);
    } else {
        const std::unique_ptr<client::Stage> stage =
            replay ? client::make_replay_stage(*renderer, replay->initial_tape, get_map_path(),
                                               options.headless)
                   : create_configured_stage(options, *renderer, save_folder);
        if (stage == nullptr) {
            return 2;
        }
        start_recording(options, *stage, recorder, session);
        WindowRequests requests;
        good = play_stage(options, *renderer, *stage, window, timer, frame, session, requests);
        if (good && stage->has_diverged()) {
            logging::log_error(kLog,
                               "the replay differs from the recording: it was made by another "
                               "build, or is incomplete");
            good = false;
        }
    }
    if (!good) {
        return 1;
    }

    if (options.screenshot_path != nullptr && !save_frame(*renderer, options.screenshot_path)) {
        logging::log_error(kLog, "could not save {}", options.screenshot_path);
        return 1;
    }
    logging::log_info(kLog,
                      "{} frames on {}; a tick took {:.3f} ms on average; {} validation messages",
                      frame, renderer->get_device_name(), get_mean_milliseconds(timer),
                      renderer->count_validation_messages());
    return options.validate && renderer->count_validation_messages() != 0 ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    fault::install_crash_handlers();
    int result = 1;
    std::string log;
    try {
        const Options options = parse_options(argc, argv);
        if (const std::optional<std::filesystem::path> file = start_log(options)) {
            log = file->string();
        }
        result = run(options);
    } catch (const std::exception& error) {
        logging::log_error(kLog, "{}", error.what());
    }
    if (result != 0 && !log.empty()) {
        // Tell anyone at a terminal where to look.
        static_cast<void>(
            std::fprintf(stderr, "ersatsz: stopped on an error: see %s\n", log.c_str()));
    }
    // This closes the window, which must outlive the renderer.
    SDL_Quit();
    return result;
}
