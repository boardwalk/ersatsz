#pragma once

#include "net/noise.h"
#include "net/peer.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// The servers that this machine has met, in hosts.txt in the user's folder: an address and
// the key that the server had on each line.
namespace user {

struct ServerAddress {
    std::string host;
    std::uint16_t port = 0;

    // As in hosts.txt, without capitals.
    [[nodiscard]] std::string format() const;
};

// Reads HOST or HOST:PORT. Returns nothing if the port is not from 1 to 65535.
[[nodiscard]] std::optional<ServerAddress> parse_server_address(std::string_view text,
                                                                std::uint16_t default_port);

[[nodiscard]] std::optional<net::Key>
find_known_key(const std::optional<std::filesystem::path>& user_folder, const std::string& where);
void save_known_key(const std::optional<std::filesystem::path>& user_folder,
                    const std::string& where, const net::Key& key);

// Empty if the server did not refuse.
[[nodiscard]] std::string_view get_refusal_reason(net::Refusal refusal);

} // namespace user
