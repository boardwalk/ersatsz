#include "user/servers.h"

#include <charconv>
#include <cstddef>
#include <system_error>

namespace user {

std::optional<ServerAddress> parse_server_address(std::string_view text,
                                                  std::uint16_t default_port) {
    const std::size_t colon = text.rfind(':');
    ServerAddress address{.host = std::string(text.substr(0, colon)), .port = default_port};
    if (colon != std::string_view::npos) {
        const std::string port(text.substr(colon + 1));
        const char* const end = port.data() + port.size();
        const std::from_chars_result read = std::from_chars(port.data(), end, address.port);
        if (read.ec != std::errc() || read.ptr != end || address.port == 0) {
            return std::nullopt;
        }
    }
    return address;
}

std::string_view get_refusal_reason(net::Refusal refusal) {
    switch (refusal) {
    case net::Refusal::Protocol:
    case net::Refusal::Build:
        return "the server is running a different build of the game";
    case net::Refusal::Full:
        return "the server is full";
    case net::Refusal::None:
        break;
    }
    return {};
}

} // namespace user
