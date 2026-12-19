// See udp.h. Sockets as POSIX has them: Linux and macOS.

#include "net/udp.h"

#include <array>
#include <cerrno>
#include <cstring>
#include <utility>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace net {

namespace {

sockaddr_in socket_address(const Address& address) {
    sockaddr_in made{};
    made.sin_family = AF_INET;
    made.sin_addr.s_addr = htonl(address.ip);
    made.sin_port = htons(address.port);
    return made;
}

class Socket final : public Udp {
public:
    Socket(int socket, std::uint16_t port) : socket_(socket), port_(port) {}
    ~Socket() override {
        ::close(socket_);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    Socket(Socket&&) = delete;
    Socket& operator=(Socket&&) = delete;

    [[nodiscard]] std::uint16_t port() const override {
        return port_;
    }

    void send(const Address& to, std::string_view bytes) override {
        const sockaddr_in address = socket_address(to);
        // One that cannot go now is one that is lost.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        ::sendto(socket_, bytes.data(), bytes.size(), 0,
                 reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    }

    [[nodiscard]] std::optional<std::pair<Address, std::string>> receive() override {
        // Longer than anything of ours: what is longer is not ours, and is
        // cut short, and not read as ours.
        std::array<char, 2048> bytes{};
        sockaddr_in from{};
        socklen_t length = sizeof(from);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const ssize_t read = ::recvfrom(socket_, bytes.data(), bytes.size(), 0,
                                        reinterpret_cast<sockaddr*>(&from), &length);
        if (read < 0) {
            return std::nullopt;
        }
        return std::pair(Address{.ip = ntohl(from.sin_addr.s_addr), .port = ntohs(from.sin_port)},
                         std::string(bytes.data(), static_cast<std::size_t>(read)));
    }

private:
    int socket_;
    std::uint16_t port_;
};

} // namespace

std::unique_ptr<Udp> open_udp(std::uint16_t port, bool only_this_machine, std::string* why) {
    const auto failed = [&](int socket) -> std::unique_ptr<Udp> {
        if (why != nullptr) {
            *why = std::strerror(errno);
        }
        if (socket >= 0) {
            ::close(socket);
        }
        return nullptr;
    };
    const int socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket < 0) {
        return failed(socket);
    }
    // Asking for a datagram never waits for one.
    const int flags = ::fcntl(socket, F_GETFL, 0);
    // NOLINTNEXTLINE(bugprone-signed-bitwise): the flags are whole numbers as POSIX has them.
    if (flags < 0 || ::fcntl(socket, F_SETFL, flags | O_NONBLOCK) < 0) {
        return failed(socket);
    }
    sockaddr_in address =
        socket_address({.ip = only_this_machine ? kThisMachine : INADDR_ANY, .port = port});
    socklen_t length = sizeof(address);
    // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast)
    if (::bind(socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0 ||
        ::getsockname(socket, reinterpret_cast<sockaddr*>(&address), &length) < 0) {
        return failed(socket);
    }
    // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
    return std::make_unique<Socket>(socket, ntohs(address.sin_port));
}

std::optional<Address> address_of(const std::string& machine, std::uint16_t port) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* found = nullptr;
    if (::getaddrinfo(machine.c_str(), nullptr, &hints, &found) != 0 || found == nullptr) {
        return std::nullopt;
    }
    sockaddr_in first{};
    std::memcpy(&first, found->ai_addr, sizeof(first));
    ::freeaddrinfo(found);
    return Address{.ip = ntohl(first.sin_addr.s_addr), .port = port};
}

} // namespace net
