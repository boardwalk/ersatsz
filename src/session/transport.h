#pragma once

#include "net/peer.h"
#include "session/link.h"
#include "session/server.h"
#include "session/wire.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>

// Connects links over the network. Messages that can be lost are sent loose,
// and the rest in order.
namespace session {

// Hosts refuse clients with another number. Leave it alone until the game is
// released: nothing before then needs it raised.
constexpr std::uint64_t kBuild = 26;

constexpr std::uint16_t kPort = 24642;

// Gives every client that connects a link to the host.
class HostTransport {
public:
    // Clients recognize the host by its keys.
    HostTransport(Server& host, std::unique_ptr<net::Datagrams> datagrams, std::uint64_t seed,
                  const net::KeyPair& own);

    // Call these before and after each tick. Packets only leave at the host's send
    // rate, with the messages of the ticks since the last ones.
    void receive();
    void send();

    [[nodiscard]] std::size_t count_clients() const {
        return links_.size();
    }

private:
    Server& host_;
    net::Server server_;
    struct RemoteLink {
        std::shared_ptr<Link> link;
        // The newest tick that was too large to be sent loose, and is sure to arrive.
        timing::Tick newest_ordered;
        // The world time when packets leave next, in seconds, and the ticks waiting.
        double next_send_time = 0.0;
        std::uint64_t unsent_ticks = 0;
        bool has_logged_unreadable = false;
    };
    void send_if_due(std::uint64_t id, RemoteLink& remote);

    std::map<std::uint64_t, RemoteLink> links_;
    std::uint64_t connected_ = 0; // since the start
};

// A link to a host on another machine.
class ClientTransport {
public:
    // `expected` is the host's key, if the client has met it before.
    ClientTransport(std::unique_ptr<net::Datagrams> datagrams, const net::Address& host,
                    std::string map_path, std::uint64_t seed, const net::KeyPair& own,
                    std::optional<net::Key> expected = std::nullopt);

    [[nodiscard]] const std::shared_ptr<Link>& get_link() const {
        return link_;
    }

    void receive();
    void send();

    // Call with the host's rate once it is known, and when it changes.
    void set_tick_rate(timing::TickRate tick_rate) {
        client_.set_tick_rate(tick_rate);
    }

    [[nodiscard]] bool is_connected() {
        return client_.get_connection() != nullptr;
    }
    [[nodiscard]] net::Refusal get_refusal() const {
        return client_.get_refusal();
    }
    // True if it said goodbye, as when it stops.
    [[nodiscard]] bool has_server_left() const {
        return client_.has_server_left();
    }
    [[nodiscard]] bool has_timed_out() const {
        return client_.is_gone();
    }
    [[nodiscard]] std::uint64_t count_unreadable() const {
        return unreadable_;
    }
    [[nodiscard]] const std::optional<net::Key>& get_host_key() const {
        return client_.get_host_key();
    }

private:
    net::Client client_;
    MessageReader reader_;
    std::shared_ptr<Link> link_;
    std::uint64_t unreadable_ = 0;
};

} // namespace session
