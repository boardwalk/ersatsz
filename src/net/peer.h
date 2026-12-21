#pragma once

#include "chance/chance.h"
#include "net/connection.h"
#include "net/datagrams.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace net {

// The way two ends find each other, which this build of the transport
// speaks. It goes up whenever a datagram means something else.
constexpr std::uint32_t kProtocol = 3;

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
    // The server is not the one the client was told to expect: it has
    // another key than that one had.
    Stranger = 4,
};

// The end that waits to be found: a server, with a connection for each
// client that has found it.
//
// Finding is three datagrams, which carry the three messages by which the
// two ends agree keys (net/noise.h). A client says hello, with the protocol
// it speaks, which build of the game it is, a number of its own choosing
// and the first message. The server answers that number with the
// connection it has made for the client and the second message, or with
// why not; and answers the same hello again the same way, since either may
// be lost. The client finishes with the third message, and from then on
// every datagram between them is a sealed packet of that connection.
//
// Each end has keys of its own that it keeps, and learns the other's in the
// exchange: the server knows a client by its key whenever it comes, and a
// client that was told which key to expect of the server has nothing to do
// with one that has another.
//
// The connection is not there for anyone, and nothing is sent on it, until
// the client has finished: only then has it shown that it had the answer.
// So a hello that gives someone else's address has one answer sent there,
// no longer than the hello, and takes no client's place. A packet is known
// for the connection's by its seal and not by where it comes from, so an
// end whose address changes is still itself. An end that is done says
// goodbye, in a packet like any other, and the other need not wait to find
// it gone.
class Server {
public:
    // `build` is which build of the game this is: only a client of the
    // same is let in. `seed` is for the numbers connections are known by.
    // `own` is the server's own keys. With a `dictionary`, what packets
    // carry goes packed with it (net/pack.h): a client has to have the
    // same, as one of the same build does.
    Server(std::unique_ptr<Datagrams> datagrams, std::uint64_t build, std::uint64_t seed,
           const KeyPair& own, std::size_t most_clients = 64, std::string_view dictionary = {});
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
    // A connection, by its number: nothing if there is none. And the key
    // its client is known by.
    [[nodiscard]] Connection* connection(std::uint64_t id);
    [[nodiscard]] std::optional<Key> key_of(std::uint64_t id) const;

private:
    // A client: where it is, the number it said hello with, when its
    // connection was made, whether it has finished, whether it has gone,
    // and the connection. Until it has finished, the exchange of keys as
    // far as it has got and the answer that was sent; after, its key.
    struct Client {
        Address address;
        std::uint64_t greeting = 0;
        std::uint64_t made = 0;
        bool shown = false;
        bool gone = false;
        Connection connection;
        std::optional<Handshake> agreeing;
        std::string answer;
        Key key{};
    };

    void hello(const Address& from, std::string_view datagram);
    void finish(const Address& from, std::string_view datagram);
    void packet(const Address& from, std::string_view datagram);
    void let_go(std::uint64_t id, Client& client);

    std::unique_ptr<Datagrams> datagrams_;
    // What packs what packets carry, if they are packed.
    std::shared_ptr<Packer> packer_;
    std::uint64_t build_;
    KeyPair own_;
    std::size_t most_clients_;
    chance::Stream chance_;
    std::uint64_t now_ = 0;
    std::map<std::uint64_t, std::unique_ptr<Client>> clients_;
    std::vector<std::uint64_t> came_;
    std::vector<std::uint64_t> went_;
};

// The end that finds the other: a client, with its one connection to a
// server once the server has answered.
class Client {
public:
    // `own` is the client's own keys; `expected` is the key the server is
    // to have, if the client was told one: a server with another is a
    // stranger. With a `dictionary`, what packets carry goes packed with
    // it, as the server's do.
    Client(std::unique_ptr<Datagrams> datagrams, const Address& server, std::uint64_t build,
           std::uint64_t seed, const KeyPair& own, std::optional<Key> expected = std::nullopt,
           std::string_view dictionary = {});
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
    // The server's key, once it has answered.
    [[nodiscard]] const std::optional<Key>& host_key() const {
        return host_key_;
    }
    // Whether the server has not answered, or has not been heard from, for
    // too long.
    [[nodiscard]] bool gone() const {
        return gone_;
    }

private:
    void hear(const Address& from, std::string_view datagram);
    void welcomed(const Address& from, std::string_view datagram);

    std::unique_ptr<Datagrams> datagrams_;
    // What packs what packets carry, if they are packed.
    std::shared_ptr<Packer> packer_;
    Address server_;
    std::uint64_t build_;
    std::uint64_t greeting_;
    std::uint64_t now_ = 0;
    // The hello, as it is said until it is answered.
    std::string hello_;
    std::optional<Connection> connection_;
    // The exchange of keys, and the key the server is to have if one was
    // told; the server's key, and the last of the three messages, said
    // again until the server is heard to have had it.
    Handshake agreeing_;
    std::optional<Key> expected_;
    std::optional<Key> host_key_;
    std::string finish_;
    // When the server answered.
    std::uint64_t heard_ = 0;
    Refusal refused_ = Refusal::None;
    bool gone_ = false;
};

} // namespace net
