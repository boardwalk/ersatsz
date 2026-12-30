#include "client/startup.h"

#include "assets/assets.h"
#include "client/client_settings.h"
#include "client/hosts.h"
#include "dungeon/generator.h"
#include "logging/logging.h"
#include "script/scripts.h"
#include "session/transport.h"
#include "user/folder.h"
#include "user/servers.h"
#include "world/position.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <print>
#include <span>
#include <string_view>

namespace client {

namespace {

const logging::Tag kLog("client");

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

// A kind of dungeon and a seed may follow the name, as in made:KIND:7, made:KIND
// and made:7. Returns false if the seed is invalid.
bool parse_scene(std::string_view value, Options& options) {
    const std::size_t colon = value.find(':');
    options.scene = value.substr(0, colon);
    if (colon == std::string_view::npos) {
        return true;
    }
    std::string_view rest = value.substr(colon + 1);
    if (!rest.empty() && (rest.front() < '0' || rest.front() > '9')) {
        const std::size_t end = rest.find(':');
        options.dungeon = rest.substr(0, end);
        if (end == std::string_view::npos) {
            return true;
        }
        rest = rest.substr(end + 1);
    }
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), options.seed);
    return error == std::errc() && end == rest.data() + rest.size();
}

// Returns false if the option is unknown or its value is invalid.
bool parse_option_with_value(std::string_view name, const char* value, Options& options) {
    if (name == "--screenshot") {
        options.screenshot_path = value;
    } else if (name == "--scene") {
        options.scene_given = true;
        return parse_scene(value, options);
    } else if (name == "--camera") {
        options.has_camera = parse_numbers(value, options.camera);
        return options.has_camera;
    } else if (name == "--start") {
        options.has_start = parse_numbers(value, options.start);
        return options.has_start;
    } else if (name == "--away") {
        options.has_lag = parse_numbers(value, options.lag);
        return options.has_lag;
    } else if (name == "--size") {
        return parse_size(value, options.size);
    } else if (name == "--character") {
        options.character = value;
    } else if (name == "--serve") {
        options.serve = parse_listen_address(value);
        return options.serve.has_value();
    } else if (name == "--open") {
        options.open = parse_listen_address(value);
        return options.open.has_value();
    } else if (name == "--join") {
        options.join = value;
        return user::parse_server_address(value, session::kPort).has_value();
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
    } else if (name == "--game") {
        options.game = value;
    } else if (name == "--interface") {
        options.interface = value;
    } else if (name == "--frames") {
        options.max_frames = std::strtoull(value, nullptr, 10);
    } else {
        return false;
    }
    return true;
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

std::optional<SimulatedLag> get_simulated_lag(const Options& options) {
    if (!options.has_lag) {
        return std::nullopt;
    }
    return SimulatedLag{
        .delay = std::max(options.lag[0], 0.0) / 1000.0,
        .jitter = std::max(options.lag[1], 0.0) / 1000.0,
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

HostOptions make_host_options(const Options& options) {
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

PlayerSetup make_player_setup(const Options& options) {
    PlayerSetup players{
        .first = {.account = options.login, .password = {}, .character = options.character},
        .can_ask = !options.headless,
    };
    if (options.headless) {
        players.first.password = read_password;
    }
    return players;
}

std::string get_dungeon_kind(const Options& options) {
    return options.dungeon.value_or(
        dungeon::Generator(script::read_scripts()).get_kinds().front().plans.front());
}

std::unique_ptr<Stage> create_stage(const Options& options, render::Renderer& renderer,
                                    const std::optional<std::filesystem::path>& save_folder) {
    if (options.join) {
        return make_joined_stage(renderer, make_join_setup(options));
    }
    const int levels = static_cast<int>(std::lround(kLandLevels.get()));
    if (options.scene == "made") {
        return make_generated_stage(renderer, get_dungeon_kind(options), options.seed,
                                    has_bot(options), make_host_options(options));
    }
    if (options.scene == "land") {
        return make_land_stage(renderer, levels, options.headless, make_host_options(options));
    }
    if (options.scene == "world") {
        return make_world_stage(renderer, make_world_setup(options, save_folder));
    }
    return nullptr;
}

} // namespace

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
            std::println(stderr, "ersatsz: unknown option {}", argv[i]);
            std::exit(2);
        }
    }
    if (options.bot && options.scene != "dungeon" && options.scene != "made") {
        std::println(stderr, "ersatsz: a bot only plays the scenes dungeon and made");
        std::exit(2);
    }
    return options;
}

std::string get_map_path() {
    return assets::find("world.map").string();
}

bool is_save_folder_missing(const Options& options) {
    if (options.save_folder || options.headless || options.replay || user::get_user_folder()) {
        return false;
    }
    logging::log_error(kLog,
                       "could not find or make the user's folder, where the world is saved: {}; "
                       "give another one with --keep DIR, or --keep - to save nothing",
                       SDL_GetError());
    return true;
}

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
    return user::get_user_folder();
}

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
    const std::optional<std::filesystem::path> user_folder = user::get_user_folder();
    if (!user_folder) {
        return std::nullopt;
    }
    return *user_folder / default_name;
}

bool should_show_menu(const Options& options) {
    if (options.scene == "menu") {
        return true;
    }
    return !options.headless && !options.scene_given && !options.replay && !options.join &&
           !options.open && !options.bot && !options.has_lag;
}

JoinSetup make_join_setup(const Options& options) {
    JoinSetup setup{
        .server = {},
        .map = get_map_path(),
        .players = make_player_setup(options),
        .deterministic = options.headless,
        .keep_time = options.headless,
        .record = should_record(options),
        .user_folder = get_save_folder(options),
    };
    setup.server = user::parse_server_address(options.join.value_or(std::string()), session::kPort)
                       .value_or(user::ServerAddress());
    return setup;
}

WorldSetup make_world_setup(const Options& options,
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

std::unique_ptr<session::Server>
create_host(const Options& options, const std::optional<std::filesystem::path>& save_folder) {
    if (options.scene == "made") {
        return create_level_host(
            game::make_generated_dungeon_recipe(get_dungeon_kind(options), options.seed),
            options.bot);
    }
    if (options.scene == "land") {
        return create_level_host(
            game::make_trial_land_recipe(static_cast<int>(std::lround(kLandLevels.get()))), false);
    }
    return options.scene == "world" ? create_world_host(make_world_setup(options, save_folder))
                                    : nullptr;
}

std::unique_ptr<Stage>
create_configured_stage(const Options& options, render::Renderer& renderer,
                        const std::optional<std::filesystem::path>& save_folder) {
    std::unique_ptr<Stage> stage = create_stage(options, renderer, save_folder);
    if (stage == nullptr && options.join) {
        // Already logged.
    } else if (stage == nullptr && options.scene == "world") {
        logging::log_error(kLog, "could not start the world");
    } else if (stage == nullptr && options.scene == "made") {
        logging::log_error(kLog, "there is no kind of dungeon named {}", get_dungeon_kind(options));
    } else if (stage == nullptr) {
        logging::log_error(kLog, "unknown scene {}", options.scene);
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

} // namespace client
