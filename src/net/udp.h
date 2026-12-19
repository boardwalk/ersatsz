#pragma once

#include "net/datagrams.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace net {

// A UDP socket: datagrams to and from other machines, or this one.
class Udp : public Datagrams {
public:
    // The port it is on.
    [[nodiscard]] virtual std::uint16_t port() const = 0;
};

// Opens a socket on a port of this machine, or on any free one if the port
// is nought; on every address the machine has, or only the one it reaches
// itself by. Nothing, and `why` says why if it is given, if that cannot be
// done.
[[nodiscard]] std::unique_ptr<Udp> open_udp(std::uint16_t port, bool only_this_machine,
                                            std::string* why = nullptr);

// Where a machine is reached, from its name or its address as written and
// a port: nothing if there is no such machine to be found.
[[nodiscard]] std::optional<Address> address_of(const std::string& machine, std::uint16_t port);

// The address a machine reaches itself by.
constexpr std::uint32_t kThisMachine = 0x7F000001;

} // namespace net
