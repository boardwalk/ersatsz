#pragma once

#include "net/connection.h"
#include "net/datagrams.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string_view>
#include <vector>

namespace net {

// The way two ends find each other, which this build of the transport
// speaks. It goes up whenever a datagram means something else.
constexpr std::uint32_t kProtocol = 1;

// How long an end that has not been heard from is waited for before it is
// taken to have gone, in ticks: ten seconds.
constexpr std::uint64_t kGoneAfter = 600;

// Why a client was not let in.
enum class Refusal : std::uint8_t {
    None = 0,
    // It speaks another protocol, or is another build of the game.
    Protocol = 1,
    Build = 2,
    // The server has as many clients as it takes.
    Full = 3,
};

// The end that waits to be found: a server, with a connection for each
// client that has found it.
//
// A client says hello, with the protocol it speaks, which build of the game
// it is, and a number of its own choosing. The server answers that number
// with the connection it has made for the client, or with why not; and
// answers the same hello again the same way, since either may be lost.
// From then on every datagram between them is a packet of that connection.
// Nothing is secret and nothing is proved yet: the hello is where the two
// will agree a key, and the packets are made to be sealed with it.
class Server {
public:
    // `build` is which build of the game this is: only a client of the
    // same is let in. `seed` is for the numbers connections are known by.
    Server(std::unique_ptr<Datagrams> datagrams, std::uint64_t build, std::uint64_t seed,
           std::size_t most_clients = 64);

    // One tick: takes what has come, and sends what is to go.
    void tick();

    // The connections that have been made, and those that have gone, since
    // last asked: each by its number. One that has gone is no longer here.
    [[nodiscard]] std::vector<std::uint64_t> came();
    [[nodiscard]] std::vector<std::uint64_t> went();
    // A connection, by its number: nothing if there is none.
    [[nodiscard]] Connection* connection(std::uint64_t id);

private:
    // A client: where it is, the number it said hello with, when its
    // connection was made, and the connection.
    struct Client {
        Address address;
        std::uint64_t greeting = 0;
        std::uint64_t made = 0;
        Connection connection;
    };

    void hello(const Address& from, std::string_view datagram);

    std::unique_ptr<Datagrams> datagrams_;
    std::uint64_t build_;
    std::size_t most_clients_;
    std::mt19937_64 chance_;
    std::uint64_t now_ = 0;
    std::map<std::uint64_t, std::unique_ptr<Client>> clients_;
    std::vector<std::uint64_t> came_;
    std::vector<std::uint64_t> went_;
};

// The end that finds the other: a client, with its one connection to a
// server once the server has answered.
class Client {
public:
    Client(std::unique_ptr<Datagrams> datagrams, const Address& server, std::uint64_t build,
           std::uint64_t seed);

    // One tick: says hello until it is answered, and from then on takes
    // what has come and sends what is to go.
    void tick();

    // The connection, once there is one and for as long as the server is
    // heard from.
    [[nodiscard]] Connection* connection();
    // Why the server did not let it in, if it did not.
    [[nodiscard]] Refusal refused() const {
        return refused_;
    }
    // Whether the server has not answered, or has not been heard from, for
    // too long.
    [[nodiscard]] bool gone() const {
        return gone_;
    }

private:
    void hear(std::string_view datagram);

    std::unique_ptr<Datagrams> datagrams_;
    Address server_;
    std::uint64_t build_;
    std::uint64_t greeting_;
    std::uint64_t now_ = 0;
    std::optional<Connection> connection_;
    // When the server answered.
    std::uint64_t heard_ = 0;
    Refusal refused_ = Refusal::None;
    bool gone_ = false;
};

} // namespace net
