#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// The transport: how bytes get between a host and its clients on other
// machines, over UDP. See net/connection.h for what it gives, and
// net/peer.h for how two ends find each other.
namespace net {

// Where a machine is reached: an IPv4 address, as one number with its
// first part highest, and a port.
struct Address {
    std::uint32_t ip = 0;
    std::uint16_t port = 0;

    auto operator<=>(const Address&) const = default;
};

// Something that sends and takes datagrams: bytes that go whole or not at
// all, may be lost, may come twice and may come out of order. A UDP socket
// is one (net/udp.h); so is anything made up to stand for a network.
class Datagrams {
public:
    Datagrams() = default;
    virtual ~Datagrams() = default;
    Datagrams(const Datagrams&) = delete;
    Datagrams& operator=(const Datagrams&) = delete;
    Datagrams(Datagrams&&) = delete;
    Datagrams& operator=(Datagrams&&) = delete;

    // Sends one. Nothing is said of whether it gets there.
    virtual void send(const Address& to, std::string_view bytes) = 0;
    // The next that has come, with where from, if one has. Never waits.
    [[nodiscard]] virtual std::optional<std::pair<Address, std::string>> receive() = 0;
};

// The most bytes sent in one datagram: what gets through nearly any
// network without being broken up.
constexpr std::size_t kMostDatagram = 1200;

} // namespace net
