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

// Return nothing if the level cannot be made or the saved world cannot be
// read; `already_open` is set if another process has it open.
[[nodiscard]] std::unique_ptr<session::Server> create_level_host(const game::Recipe& recipe,
                                                                 bool bot);
[[nodiscard]] std::unique_ptr<session::Server> create_world_host(const WorldSetup& setup,
                                                                 bool* already_open = nullptr);

// Makes and saves new keys only if the file does not exist. Returns nothing, after logging
// the reason, if the file cannot be read or written.
[[nodiscard]] std::optional<net::KeyPair>
load_or_create_keys(const std::optional<std::filesystem::path>& file);

// Returns nothing, after logging the reason, if the address or port is
// unavailable.
[[nodiscard]] std::unique_ptr<net::Udp> listen_on(const ListenAddress& address);

// Runs without a window until interrupted, and returns the exit code. `keys`
// is the file with the host's own keys.
int run_server(std::unique_ptr<session::Server> host, const ListenAddress& address,
               const std::optional<std::filesystem::path>& keys);

} // namespace client
