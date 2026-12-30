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

// Raise this when the format of datagrams changes.
constexpr std::uint32_t kProtocol = 5;

constexpr double kTimeoutSeconds = 10.0;

enum class Refusal : std::uint8_t {
    None = 0,
    Protocol = 1,
    Build = 2,
    Full = 3,
    // The server's key is not the one that the client expected. Servers do not
    // send this.
    WrongKey = 4,
};

// Accepts clients, and keeps a connection for each. docs/network.md explains
// how they connect.
class Server {
public:
    // Only clients with the same `build` and `dictionary` can connect. Without
    // a dictionary, packets are not compressed.
    Server(std::unique_ptr<Datagrams> datagrams, std::uint64_t build, std::uint64_t seed,
           const KeyPair& own, std::size_t max_clients = 64, std::string_view dictionary = {});
    // Tells every client that it leaves.
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    Server(Server&&) = delete;
    Server& operator=(Server&&) = delete;

    void receive();
    void send();
    // `ticks` is how many ticks have passed since the last packets for this client.
    void send_to(std::uint64_t id, std::uint64_t ticks);
    void run_tick() {
        receive();
        send();
    }

    // For how often `receive` and `send` are called.
    void set_tick_rate(timing::TickRate tick_rate);

    // Returns connection ids since the last call. Disconnected ones can be
    // found until they are returned here.
    [[nodiscard]] std::vector<std::uint64_t> take_connected();
    [[nodiscard]] std::vector<std::uint64_t> take_disconnected();
    // Takes no more from a client, which hears nothing and times out.
    void disconnect(std::uint64_t id);
    [[nodiscard]] Connection* find_connection(std::uint64_t id);
    [[nodiscard]] std::optional<Key> find_key(std::uint64_t id) const;

private:
    struct Client {
        Address address;
        std::uint64_t hello_id = 0;
        std::uint64_t created_at = 0;
        // The handshake is finished.
        bool connected = false;
        bool disconnected = false;
        Connection connection;
        std::optional<Handshake> handshake;
        // Sent again if the same hello arrives again.
        std::string welcome;
        Key key{};
    };

    [[nodiscard]] std::size_t count_connected() const;
    void handle_hello(const Address& from, std::string_view datagram);
    void handle_finish(const Address& from, std::string_view datagram);
    void handle_packet(const Address& from, std::string_view datagram);
    void drop_client(std::uint64_t id, Client& client);

    std::unique_ptr<Datagrams> datagrams_;
    std::shared_ptr<Compressor> compressor_;
    std::uint64_t build_;
    KeyPair own_;
    std::size_t max_clients_;
    chance::Stream chance_;
    timing::TickRate tick_rate_;
    std::uint64_t now_ = 0;  // in ticks
    int key_steps_left_ = 0; // in this tick
    std::map<std::uint64_t, std::unique_ptr<Client>> clients_;
    std::vector<std::uint64_t> connected_;
    std::vector<std::uint64_t> disconnected_;
};

// Connects to one server.
class Client {
public:
    // With an `expected` key, a server that has another key is refused.
    Client(std::unique_ptr<Datagrams> datagrams, const Address& server, std::uint64_t build,
           std::uint64_t seed, const KeyPair& own, std::optional<Key> expected = std::nullopt,
           std::string_view dictionary = {});
    // Tells the server that it leaves.
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    Client(Client&&) = delete;
    Client& operator=(Client&&) = delete;

    void receive();
    void send();
    void run_tick() {
        receive();
        send();
    }

    // For how often `receive` and `send` are called.
    void set_tick_rate(timing::TickRate tick_rate);

    // Null before it is connected, and after the server is gone.
    [[nodiscard]] Connection* get_connection();
    [[nodiscard]] Refusal get_refusal() const {
        return refusal_;
    }
    [[nodiscard]] const std::optional<Key>& get_host_key() const {
        return host_key_;
    }
    // The server left, or was silent for too long.
    [[nodiscard]] bool has_server_left() const {
        return connection_ && connection_->has_peer_left();
    }
    [[nodiscard]] bool is_gone() const {
        return gone_;
    }

private:
    void handle_datagram(const Address& from, std::string_view datagram);
    void handle_welcome(const Address& from, std::string_view datagram);

    std::unique_ptr<Datagrams> datagrams_;
    std::shared_ptr<Compressor> compressor_;
    Address server_;
    std::uint64_t build_;
    std::uint64_t hello_id_;
    timing::TickRate tick_rate_;
    std::uint64_t now_ = 0; // in ticks
    std::string hello_datagram_;
    std::optional<Connection> connection_;
    Handshake handshake_;
    std::optional<Key> expected_;
    std::optional<Key> host_key_;
    std::string finish_datagram_;
    std::uint64_t welcomed_at_ = 0;
    Refusal refusal_ = Refusal::None;
    bool gone_ = false;
};

} // namespace net
