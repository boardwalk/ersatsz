#pragma once

#include "net/datagrams.h"

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>

namespace net {

class Udp : public Datagrams {
public:
    [[nodiscard]] virtual std::uint16_t get_port() const = 0;
    // In bytes. The system may give less than what is asked for.
    [[nodiscard]] virtual int get_receive_buffer_size() const = 0;
};

// Address 0 listens on all addresses, and port 0 picks a free port. On
// failure, returns the reason.
[[nodiscard]] std::expected<std::unique_ptr<Udp>, std::string> open_udp(const Address& on);

// Looks up a name, or reads an address.
[[nodiscard]] std::optional<Address> find_address(const std::string& machine, std::uint16_t port);

constexpr std::uint32_t kLocalhost = 0x7F000001;

} // namespace net
