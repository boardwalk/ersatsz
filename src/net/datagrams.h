#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// Carries messages between machines, over UDP. docs/network.md explains how.
namespace net {

// An IPv4 address, with its first part in the highest byte.
struct Address {
    std::uint32_t ip = 0;
    std::uint16_t port = 0;

    auto operator<=>(const Address&) const = default;
};

// Datagrams arrive whole or not at all, and maybe twice or out of order.
class Datagrams {
public:
    Datagrams() = default;
    virtual ~Datagrams() = default;
    Datagrams(const Datagrams&) = delete;
    Datagrams& operator=(const Datagrams&) = delete;
    Datagrams(Datagrams&&) = delete;
    Datagrams& operator=(Datagrams&&) = delete;

    virtual void send(const Address& to, std::string_view bytes) = 0;
    // Returns the next datagram and its sender, or nothing. Never waits.
    [[nodiscard]] virtual std::optional<std::pair<Address, std::string>> receive() = 0;
};

// In bytes. Nearly every network carries this much in one piece.
constexpr std::size_t kMaxDatagramSize = 1200;

} // namespace net
