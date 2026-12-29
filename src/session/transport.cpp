#include "session/transport.h"

#include "logging/logging.h"
#include "net/connection.h"

#include <cmath>
#include <utility>
#include <vector>

namespace session {

namespace {

const logging::Tag kLog("session");

// In bytes. Anything larger does not fit in a packet, so it is sent in order.
constexpr std::size_t kMaxLooseSize = 1000;
// A tick with 128 in one spot takes 6 ms, and one with 200 takes 12 (2026-12-29).
constexpr std::size_t kMaxClients = 128;
// The host takes a few in each tick, and the game never sends this many.
constexpr std::size_t kMaxWaitingRequests = 1000;

} // namespace

HostTransport::HostTransport(Server& host, std::unique_ptr<net::Datagrams> datagrams,
                             std::uint64_t seed, const net::KeyPair& own)
    : host_(host),
      server_(std::move(datagrams), kBuild, seed, own, kMaxClients, build_wire_dictionary()) {}

void HostTransport::receive() {
    server_.set_tick_rate(host_.get_simulation().get_tick_rate());
    server_.receive();
    for (const std::uint64_t id : server_.take_connected()) {
        // Each starts a tick after the one before, so that the work is spread out.
        const double tick = host_.get_simulation().get_tick_rate().get_seconds();
        links_.emplace(id, RemoteLink{
                               .link = host_.connect(),
                               .newest_ordered = {},
                               .next_send_time = tick * static_cast<double>(connected_),
                           });
        connected_ += 1;
    }
    for (auto& [id, remote] : links_) {
        const std::shared_ptr<Link>& link = remote.link;
        net::Connection* connection = server_.find_connection(id);
        if (connection == nullptr) {
            continue;
        }
        if (link->to_host.size() > kMaxWaitingRequests) {
            logging::log_warning(kLog, "disconnecting a client with {} requests waiting",
                                 link->to_host.size());
            server_.disconnect(id);
            continue;
        }
        for (const bool loose : {false, true}) {
            for (const std::string& wire :
                 loose ? connection->take_loose_messages() : connection->take_messages()) {
                if (const std::optional<ClientMessage> message = decode_client_message(wire)) {
                    link->to_host.push_back(*message);
                } else if (!std::exchange(remote.has_logged_unreadable, true)) {
                    logging::log_warning(kLog, "could not read a message of {} bytes from a client",
                                         wire.size());
                }
            }
        }
    }
    const std::vector<std::uint64_t> disconnected = server_.take_disconnected();
    // Handle their last messages before they leave.
    if (!disconnected.empty()) {
        host_.receive_messages();
    }
    for (const std::uint64_t id : disconnected) {
        const auto link = links_.find(id);
        if (link != links_.end()) {
            host_.disconnect(*link->second.link);
            links_.erase(link);
        }
    }
}

void HostTransport::send() {
    for (auto& [id, remote] : links_) {
        const std::shared_ptr<Link>& link = remote.link;
        net::Connection* connection = server_.find_connection(id);
        if (connection == nullptr) {
            link->to_client.clear();
            continue;
        }
        for (; !link->to_client.empty(); link->to_client.pop_front()) {
            const HostMessage& message = link->to_client.front();
            std::string wire = encode_message(message);
            if (wire.empty()) {
                continue;
            }
            if (can_be_lost(message) && wire.size() <= kMaxLooseSize) {
                connection->send_loose(std::move(wire));
                continue;
            }
            if (const TickUpdate* update = find_update(message)) {
                if (update->tick <= remote.newest_ordered) {
                    continue; // already on its way
                }
                remote.newest_ordered = update->tick;
            }
            connection->send(wire);
        }
        send_if_due(id, remote);
    }
}

void HostTransport::send_if_due(std::uint64_t id, RemoteLink& remote) {
    const game::Simulation& simulation = host_.get_simulation();
    // Half a tick early counts, because times are sums of fractions.
    const double now =
        simulation.get_world_time() + (simulation.get_tick_rate().get_seconds() / 2.0);
    const double interval = 1.0 / host_.get_send_rate();
    remote.unsent_ticks += 1;
    if (now < remote.next_send_time && remote.next_send_time <= now + interval) {
        return;
    }
    // Stays in step with its first time, or after a long tick everyone's would be the same.
    // A time far off is left from another rate or another world.
    const double passed = std::abs(now - remote.next_send_time);
    remote.next_send_time = now - std::fmod(passed, interval) + interval;
    server_.send_to(id, std::exchange(remote.unsent_ticks, 0));
}

ClientTransport::ClientTransport(std::unique_ptr<net::Datagrams> datagrams,
                                 const net::Address& host, std::string map_path, std::uint64_t seed,
                                 const net::KeyPair& own, std::optional<net::Key> expected)
    : client_(std::move(datagrams), host, kBuild, seed, own, expected, build_wire_dictionary()),
      reader_(std::move(map_path)), link_(std::make_shared<Link>()) {}

void ClientTransport::receive() {
    client_.receive();
    net::Connection* connection = client_.get_connection();
    if (connection == nullptr) {
        return;
    }
    // Ordered messages first, because a tick may need a place that came in one.
    for (const bool loose : {false, true}) {
        for (const std::string& wire :
             loose ? connection->take_loose_messages() : connection->take_messages()) {
            if (std::optional<HostMessage> message = reader_.decode(wire)) {
                link_->to_client.push_back(std::move(*message));
            } else {
                if (unreadable_ == 0) {
                    logging::log_error(kLog, "could not read a message of {} bytes from the server",
                                       wire.size());
                }
                unreadable_ += 1;
            }
        }
    }
}

void ClientTransport::send() {
    if (net::Connection* connection = client_.get_connection()) {
        for (; !link_->to_host.empty(); link_->to_host.pop_front()) {
            const ClientMessage& message = link_->to_host.front();
            std::string wire = encode_message(message);
            if (can_be_lost(message) && wire.size() <= kMaxLooseSize) {
                connection->send_loose(std::move(wire));
            } else {
                connection->send(wire);
            }
        }
    }
    client_.send();
}

} // namespace session
