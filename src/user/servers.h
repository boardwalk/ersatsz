#pragma once

#include "net/peer.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// The addresses of servers, as players type them, and why a server can refuse.
namespace user {

struct ServerAddress {
    std::string host;
    std::uint16_t port = 0;
};

// Reads HOST or HOST:PORT. Returns nothing if the port is not from 1 to 65535.
[[nodiscard]] std::optional<ServerAddress> parse_server_address(std::string_view text,
                                                                std::uint16_t default_port);

// Empty if the server did not refuse.
[[nodiscard]] std::string_view get_refusal_reason(net::Refusal refusal);

} // namespace user
