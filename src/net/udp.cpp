
#include "net/udp.h"

#include <array>
#include <cstring>
#include <expected>
#include <system_error>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
// Must come before the other headers.
#include <winsock2.h>

#include <mswsock.h>
#include <ws2tcpip.h>
#else
#include <cerrno>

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
using Length = int;

void close_socket(Handle socket) {
    ::closesocket(socket);
}

std::string get_last_error() {
    return std::system_category().message(::WSAGetLastError());
}

// Returns true if there may be more to read after the last error.
bool is_about_one_datagram() {
    const int error = ::WSAGetLastError();
    return error == WSAEMSGSIZE || error == WSAECONNRESET || error == WSAENETRESET;
}

bool initialize_sockets() {
    static const bool initialized = [] {
        WSADATA data{};
        return ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return initialized;
}

// Without SIO_UDP_CONNRESET, an undelivered datagram would make the next
// receive fail.
bool set_nonblocking(Handle socket) {
    u_long yes = 1;
    BOOL no = FALSE;
    DWORD returned = 0;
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

std::string get_last_error() {
    return std::generic_category().message(errno);
}

bool is_about_one_datagram() {
    return false;
}

bool initialize_sockets() {
    return true;
}

bool set_nonblocking(Handle socket) {
    const int flags = ::fcntl(socket, F_GETFL, 0);
    // NOLINTNEXTLINE(bugprone-signed-bitwise): POSIX flags are signed.
    return flags >= 0 && ::fcntl(socket, F_SETFL, flags | O_NONBLOCK) >= 0;
}
#endif

sockaddr_in make_socket_address(const Address& address) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_addr.s_addr = htonl(address.ip);
    result.sin_port = htons(address.port);
    return result;
}

class UdpSocket final : public Udp {
public:
    UdpSocket(Handle socket, std::uint16_t port) : socket_(socket), port_(port) {}
    ~UdpSocket() override {
        close_socket(socket_);
    }
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;
    UdpSocket(UdpSocket&&) = delete;
    UdpSocket& operator=(UdpSocket&&) = delete;

    [[nodiscard]] std::uint16_t get_port() const override {
        return port_;
    }

    [[nodiscard]] int get_receive_buffer_size() const override {
        int size = 0;
        socklen_t length = sizeof(size);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        ::getsockopt(socket_, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&size), &length);
        return size;
    }

    void send(const Address& to, std::string_view bytes) override {
        const sockaddr_in address = make_socket_address(to);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        ::sendto(socket_, bytes.data(), static_cast<Length>(bytes.size()), 0,
                 reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    }

    [[nodiscard]] std::optional<std::pair<Address, std::string>> receive() override {
        // Larger than any packet of ours. Longer datagrams are cut off, and rejected
        // later. On Windows they are errors.
        std::array<char, 2048> bytes{};
        while (true) {
            sockaddr_in from{};
            socklen_t length = sizeof(from);
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            auto* const sender = reinterpret_cast<sockaddr*>(&from);
            const auto read = ::recvfrom(socket_, bytes.data(), static_cast<Length>(bytes.size()),
                                         0, sender, &length);
            if (read >= 0) {
                return std::pair(
                    Address{.ip = ntohl(from.sin_addr.s_addr), .port = ntohs(from.sin_port)},
                    std::string(bytes.data(), static_cast<std::size_t>(read)));
            }
            if (!is_about_one_datagram()) {
                return std::nullopt;
            }
        }
    }

private:
    Handle socket_;
    std::uint16_t port_;
};

} // namespace

std::expected<std::unique_ptr<Udp>, std::string> open_udp(const Address& on) {
    const auto fail = [](Handle socket) {
        std::unexpected error(get_last_error());
        if (socket != kNoSocket) {
            close_socket(socket);
        }
        return error;
    };
    if (!initialize_sockets()) {
        return fail(kNoSocket);
    }
    const Handle socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket == kNoSocket || !set_nonblocking(socket)) {
        return fail(socket);
    }
    // Datagrams wait here during a long tick. It also works with less.
    const int receive_buffer = 4 * 1024 * 1024;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    ::setsockopt(socket, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&receive_buffer),
                 sizeof(receive_buffer));
    sockaddr_in address = make_socket_address(on);
    socklen_t length = sizeof(address);
    // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast)
    if (::bind(socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0 ||
        ::getsockname(socket, reinterpret_cast<sockaddr*>(&address), &length) < 0) {
        return fail(socket);
    }
    // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
    return std::make_unique<UdpSocket>(socket, ntohs(address.sin_port));
}

std::optional<Address> find_address(const std::string& machine, std::uint16_t port) {
    if (!initialize_sockets()) {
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
