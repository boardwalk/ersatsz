// See udp.h. Sockets as POSIX has them, on Linux and macOS, and as Windows
// has them, which differ in how a socket is held, closed and told not to
// wait, and in what went wrong.

#include "net/udp.h"

#include <array>
#include <cstring>
#include <system_error>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
// First, as the others want it.
#include <winsock2.h>

#include <mswsock.h>
#include <ws2tcpip.h>
#else
#include <cerrno>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace net {

namespace {

#ifdef _WIN32
using Handle = SOCKET;
constexpr Handle kNoSocket = INVALID_SOCKET;
// How long a datagram is, to the calls that send and receive one.
using Length = int;

void close_socket(Handle socket) {
    ::closesocket(socket);
}

std::string last_error() {
    return std::system_category().message(::WSAGetLastError());
}

// Windows' sockets are begun once, before the first is wanted.
bool sockets_begun() {
    static const bool begun = [] {
        WSADATA data{};
        return ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return begun;
}

// Asking for a datagram never waits for one; and a datagram that came back
// undelivered is not told of as a failure to receive the next.
bool keep_from_waiting(Handle socket) {
    u_long yes = 1;
    BOOL no = FALSE;
    DWORD returned = 0;
    // Windows' headers give the request as unsigned, and take it as signed.
    return ::ioctlsocket(socket, static_cast<long>(FIONBIO), &yes) == 0 &&
           ::WSAIoctl(socket, SIO_UDP_CONNRESET, &no, sizeof(no), nullptr, 0, &returned, nullptr,
                      nullptr) == 0;
}
#else
using Handle = int;
constexpr Handle kNoSocket = -1;
using Length = std::size_t;

void close_socket(Handle socket) {
    ::close(socket);
}

std::string last_error() {
    return std::generic_category().message(errno);
}

bool sockets_begun() {
    return true;
}

// Asking for a datagram never waits for one.
bool keep_from_waiting(Handle socket) {
    const int flags = ::fcntl(socket, F_GETFL, 0);
    // NOLINTNEXTLINE(bugprone-signed-bitwise): the flags are whole numbers as POSIX has them.
    return flags >= 0 && ::fcntl(socket, F_SETFL, flags | O_NONBLOCK) >= 0;
}
#endif

sockaddr_in socket_address(const Address& address) {
    sockaddr_in made{};
    made.sin_family = AF_INET;
    made.sin_addr.s_addr = htonl(address.ip);
    made.sin_port = htons(address.port);
    return made;
}

class Socket final : public Udp {
public:
    Socket(Handle socket, std::uint16_t port) : socket_(socket), port_(port) {}
    ~Socket() override {
        close_socket(socket_);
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
        ::sendto(socket_, bytes.data(), static_cast<Length>(bytes.size()), 0,
                 reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    }

    [[nodiscard]] std::optional<std::pair<Address, std::string>> receive() override {
        // Longer than anything of ours: what is longer is not ours, and is
        // cut short, and not read as ours.
        std::array<char, 2048> bytes{};
        sockaddr_in from{};
        socklen_t length = sizeof(from);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const auto read = ::recvfrom(socket_, bytes.data(), static_cast<Length>(bytes.size()), 0,
                                     reinterpret_cast<sockaddr*>(&from), &length);
        if (read < 0) {
            return std::nullopt;
        }
        return std::pair(Address{.ip = ntohl(from.sin_addr.s_addr), .port = ntohs(from.sin_port)},
                         std::string(bytes.data(), static_cast<std::size_t>(read)));
    }

private:
    Handle socket_;
    std::uint16_t port_;
};

} // namespace

std::unique_ptr<Udp> open_udp(const Address& on, std::string* why) {
    const auto failed = [&](Handle socket) -> std::unique_ptr<Udp> {
        if (why != nullptr) {
            *why = last_error();
        }
        if (socket != kNoSocket) {
            close_socket(socket);
        }
        return nullptr;
    };
    if (!sockets_begun()) {
        return failed(kNoSocket);
    }
    const Handle socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket == kNoSocket || !keep_from_waiting(socket)) {
        return failed(socket);
    }
    sockaddr_in address = socket_address(on);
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
    if (!sockets_begun()) {
        return std::nullopt;
    }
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
