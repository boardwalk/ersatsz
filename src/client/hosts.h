#pragma once

#include "client/stage.h"
#include "game/host.h"
#include "game/level.h"
#include "net/noise.h"
#include "net/udp.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>

namespace client {

// The host of a level on its own, made from a recipe; and of the world, as
// the world scene has it. Nothing if nothing makes a level from that, or
// what is kept of the world cannot be read; `taken` is then whether it is
// open already (game::open_world). With `bot`, a bot plays for
// every player.
[[nodiscard]] std::unique_ptr<session::Server> level_host(const game::Recipe& recipe, bool bot);
[[nodiscard]] std::unique_ptr<session::Server> world_host(const WorldSetup& setup,
                                                          bool* taken = nullptr);

// An end's own keys (net/noise.h), as kept in a file: read from it, or made
// and written there if it is not there yet, for the end to be the same one
// next time. With no file, or one that cannot be written, made for this
// once.
[[nodiscard]] net::KeyPair kept_keys(const std::optional<std::filesystem::path>& file);

// The socket a host is found on by clients over the transport. Nothing,
// having said why, if there is no such address on this machine or the
// port cannot be had.
[[nodiscard]] std::unique_ptr<net::Udp> listen_on(const Listening& where);

// Has a host go on with no window, a tick a sixtieth of a second, found by
// clients over the transport, until the program is told to stop. What it
// kept is kept as it goes. The program's result.
//
// `keys` is the file the host's own keys are kept in, if they are kept.
int serve(std::unique_ptr<session::Server> host, const Listening& where,
          const std::optional<std::filesystem::path>& keys);

} // namespace client
