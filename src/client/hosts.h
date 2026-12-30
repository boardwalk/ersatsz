#pragma once

#include "client/stage.h"
#include "game/level.h"
#include "net/noise.h"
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

// Reads this machine's keys from identity.key in the folder. Makes and saves new ones only if
// the file does not exist. Returns nothing, after logging the reason, if that fails.
[[nodiscard]] std::optional<net::KeyPair>
load_or_create_keys(const std::optional<std::filesystem::path>& folder);

// A saved world has its own keys. Others use this machine's.
[[nodiscard]] std::optional<net::KeyPair>
load_host_keys(const session::Server& host, const std::optional<std::filesystem::path>& folder);

// Returns nothing, after logging the reason, if the address or port is
// unavailable.
[[nodiscard]] std::unique_ptr<net::Udp> listen_on(const ListenAddress& address);

// Runs without a window until interrupted, and returns the exit code. `folder`
// has this machine's keys, for a host without a saved world.
int run_server(std::unique_ptr<session::Server> host, const ListenAddress& address,
               const std::optional<std::filesystem::path>& folder);

} // namespace client
