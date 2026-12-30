#pragma once

#include "client/stage.h"
#include "render/renderer.h"
#include "session/server.h"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

// The options given at startup (docs/running.md), and the worlds, hosts and
// connections made from them.
namespace client {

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
    // The kind of dungeon for the "made" scene, or nothing for the game's first kind.
    std::optional<std::string> dungeon;
    std::uint64_t seed = 1;
    // The folder with the scripts of another game than the one in assets/.
    std::optional<std::string> game;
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
    std::optional<ListenAddress> serve;
    std::optional<ListenAddress> open;
    std::optional<std::string> join;
    std::optional<std::string> login;
    std::optional<std::string> character;
};

// Exits if they are wrong.
[[nodiscard]] Options parse_options(int argc, char** argv);

[[nodiscard]] std::string get_map_path();

// Returns nothing if the world is not to be saved.
// Logs the reason if the world should be saved and there is no folder for it.
[[nodiscard]] bool is_save_folder_missing(const Options& options);
[[nodiscard]] std::optional<std::filesystem::path> get_save_folder(const Options& options);

// `path` is the one given at startup, if any. A headless run uses none by
// default, except in a replay.
[[nodiscard]] std::optional<std::filesystem::path>
get_config_path(const Options& options, const std::optional<std::string>& path,
                const char* default_name);

[[nodiscard]] bool should_show_menu(const Options& options);
[[nodiscard]] JoinSetup make_join_setup(const Options& options);
[[nodiscard]] WorldSetup make_world_setup(const Options& options,
                                          const std::optional<std::filesystem::path>& save_folder);

// Returns nothing if there is no such scene.
[[nodiscard]] std::unique_ptr<session::Server>
create_host(const Options& options, const std::optional<std::filesystem::path>& save_folder);

// On failure, logs the reason and returns nothing.
[[nodiscard]] std::unique_ptr<Stage>
create_configured_stage(const Options& options, render::Renderer& renderer,
                        const std::optional<std::filesystem::path>& save_folder);

} // namespace client
