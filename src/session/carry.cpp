#include "session/carry.h"

#include "net/connection.h"

#include <utility>
#include <variant>
#include <vector>

namespace session {

namespace {

// The longest thing sent loose: what is longer goes in order, since a
// packet would not hold it.
constexpr std::size_t kLongestLoose = 1000;
// The most clients on other machines a host has.
constexpr std::size_t kMostClients = 64;

} // namespace

Hosting::Hosting(Server& host, std::unique_ptr<net::Datagrams> datagrams, std::uint64_t seed,
                 const net::KeyPair& own)
    : host_(host),
      server_(std::move(datagrams), kBuild, seed, own, kMostClients, wire_dictionary()) {}

void Hosting::receive() {
    server_.receive();
    for (const std::uint64_t id : server_.came()) {
        links_.emplace(id, host_.connect());
    }
    for (const auto& [id, link] : links_) {
        net::Connection* connection = server_.connection(id);
        if (connection == nullptr) {
            continue;
        }
        // What is not something a client asks is passed by.
        for (const bool loose : {false, true}) {
            for (const std::string& wire :
                 loose ? connection->received_loose() : connection->received()) {
                if (const std::optional<ClientMessage> asked = asked_of(wire)) {
                    link->asked.push_back(*asked);
                }
            }
        }
    }
    // Those that have gone, once the last they asked has been heard: where
    // a flying character is to be put down, for one.
    const std::vector<std::uint64_t> went = server_.went();
    if (!went.empty()) {
        host_.hear();
    }
    for (const std::uint64_t id : went) {
        const auto link = links_.find(id);
        if (link != links_.end()) {
            host_.disconnect(*link->second);
            links_.erase(link);
        }
    }
}

void Hosting::send() {
    for (const auto& [id, link] : links_) {
        net::Connection* connection = server_.connection(id);
        if (connection == nullptr) {
            link->told.clear();
            continue;
        }
        for (; !link->told.empty(); link->told.pop_front()) {
            const HostMessage& told = link->told.front();
            std::string wire = wire_of(told);
            if (wire.empty()) {
                continue;
            }
            if (may_be_lost(told) && wire.size() <= kLongestLoose) {
                connection->send_loose(std::move(wire));
            } else {
                connection->send(wire);
            }
        }
    }
    server_.send();
}

Joining::Joining(std::unique_ptr<net::Datagrams> datagrams, const net::Address& host,
                 std::string map_path, std::uint64_t seed, const net::KeyPair& own,
                 std::optional<net::Key> expected)
    : client_(std::move(datagrams), host, kBuild, seed, own, expected, wire_dictionary()),
      reading_(std::move(map_path)), link_(std::make_shared<Link>()) {}

void Joining::receive() {
    client_.receive();
    net::Connection* connection = client_.connection();
    if (connection == nullptr) {
        return;
    }
    // What comes in order first: a tick may need a site told that way.
    for (const bool loose : {false, true}) {
        for (const std::string& wire :
             loose ? connection->received_loose() : connection->received()) {
            if (std::optional<HostMessage> told = reading_.told(wire)) {
                link_->told.push_back(std::move(*told));
            } else {
                garbled_ += 1;
            }
        }
    }
}

void Joining::send() {
    if (net::Connection* connection = client_.connection()) {
        for (; !link_->asked.empty(); link_->asked.pop_front()) {
            const ClientMessage& asked = link_->asked.front();
            std::string wire = wire_of(asked);
            if (may_be_lost(asked) && wire.size() <= kLongestLoose) {
                connection->send_loose(std::move(wire));
            } else {
                connection->send(wire);
            }
        }
    }
    client_.send();
}

} // namespace session
