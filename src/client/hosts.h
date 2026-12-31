#pragma once

#include "client/stage.h"
#include "game/level.h"
#include "net/udp.h"
#include "session/server.h"

#include <filesystem>
#include <memory>
#include <optional>

namespace client {

struct WorldSetup {
    std::string map;
    // Nothing is saved if unset.
    std::optional<std::filesystem::path> save_folder;
    int levels = land::kLandLevels;
    std::optional<world::Cell> start;
    // Flattens the land to 100 m above the sea.
    bool flat = true;
};

// Return nothing if the level cannot be made or the saved world cannot be
// read; `already_open` is set if another process has it open.
[[nodiscard]] std::unique_ptr<session::Server> create_level_host(const game::Recipe& recipe,
                                                                 bool bot);
[[nodiscard]] std::unique_ptr<session::Server> create_world_host(const WorldSetup& setup,
                                                                 bool* already_open = nullptr);

// Returns nothing, after logging the reason, if the address or port is
// unavailable.
[[nodiscard]] std::unique_ptr<net::Udp> listen_on(const ListenAddress& address);

// Runs without a window until interrupted, and returns the exit code.
int run_server(std::unique_ptr<session::Server> host, const ListenAddress& address);

} // namespace client
