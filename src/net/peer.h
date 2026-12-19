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
constexpr std::uint32_t kProtocol = 2;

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
//
// The connection is not there for anyone, and nothing is sent on it, until
// a packet of it has come from where the hello came from: only then has
// the client shown that it is where it says, by having had the answer. So
// a hello that gives someone else's address has one short answer sent
// there and no more, and takes no client's place. An end that is done
// says goodbye, and the other need not wait to find it gone.
//
// Nothing is secret and nothing is proved beyond that yet: the hello is
// where the two will agree a key, and the packets are made to be sealed
// with it.
class Server {
public:
    // `build` is which build of the game this is: only a client of the
    // same is let in. `seed` is for the numbers connections are known by.
    Server(std::unique_ptr<Datagrams> datagrams, std::uint64_t build, std::uint64_t seed,
           std::size_t most_clients = 64);
    // Says goodbye to every client.
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    Server(Server&&) = delete;
    Server& operator=(Server&&) = delete;

    // One tick, in two parts, for whoever uses the connections to come
    // between: takes what has come; and sends what is to go.
    void receive();
    void send();
    void tick() {
        receive();
        send();
    }

    // The connections that have been made, and those that have gone, since
    // last asked: each by its number. One that has gone is still here, with
    // what came on it last, until this has said so; then it is not.
    [[nodiscard]] std::vector<std::uint64_t> came();
    [[nodiscard]] std::vector<std::uint64_t> went();
    // A connection, by its number: nothing if there is none.
    [[nodiscard]] Connection* connection(std::uint64_t id);

private:
    // A client: where it is, the number it said hello with, when its
    // connection was made, whether a packet of it has come, whether it has
    // gone, and the connection.
    struct Client {
        Address address;
        std::uint64_t greeting = 0;
        std::uint64_t made = 0;
        bool shown = false;
        bool gone = false;
        Connection connection;
    };

    void hello(const Address& from, std::string_view datagram);
    void packet(const Address& from, std::string_view datagram, bool bye);
    void let_go(std::uint64_t id, Client& client);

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
    // Says goodbye to the server.
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    Client(Client&&) = delete;
    Client& operator=(Client&&) = delete;

    // One tick, in two parts: takes what has come; and says hello until
    // it is answered, and from then on sends what is to go.
    void receive();
    void send();
    void tick() {
        receive();
        send();
    }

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
    void hear(const Address& from, std::string_view datagram);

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
