#pragma once

#include "client/stage.h"
#include "host/host.h"
#include "host/level.h"
#include "net/udp.h"

#include <cstdint>
#include <memory>

namespace client {

// The host of a level on its own, made from a recipe; and of the world, as
// the world scene has it. Nothing if nothing makes a level from that, or
// what is kept of the world cannot be read. With `bot`, a bot plays for
// every player.
[[nodiscard]] std::unique_ptr<host::Host> level_host(const host::Recipe& recipe, bool bot);
[[nodiscard]] std::unique_ptr<host::Host> world_host(const WorldSetup& setup);

// The socket a host is found on by clients over the transport. Nothing,
// having said why, if there is no such address on this machine or the
// port cannot be had.
[[nodiscard]] std::unique_ptr<net::Udp> listen_on(const Listening& where);

// Has a host go on with no window, a tick a sixtieth of a second, found by
// clients over the transport, until the program is told to stop. What it
// kept is kept as it goes. The program's result.
int serve(std::unique_ptr<host::Host> host, const Listening& where);

} // namespace client
