#include "net/peer.h"

#include "net/bytes.h"

#include <algorithm>
#include <string>
#include <utility>

namespace net {

namespace {

// A hello is said again this often until it is answered: a quarter of a
// second.
constexpr std::uint64_t kHelloEvery = 15;

// A hello is as long as the longest answer to it and longer, so that
// nobody can have a server send more than they sent it to somewhere else.
constexpr std::size_t kHelloLength = 64;

std::string hello_of(std::uint64_t build, std::uint64_t greeting) {
    Writer hello;
    hello.u8(static_cast<std::uint8_t>(Kind::Hello));
    hello.u32(kProtocol);
    hello.u64(build);
    hello.u64(greeting);
    hello.bytes(std::string(kHelloLength - hello.size(), '\0'));
    return hello.take();
}

std::string welcome_of(std::uint64_t greeting, std::uint64_t id) {
    Writer welcome;
    welcome.u8(static_cast<std::uint8_t>(Kind::Welcome));
    welcome.u64(greeting);
    welcome.u64(id);
    return welcome.take();
}

std::string refusal_of(std::uint64_t greeting, Refusal why) {
    Writer refusal;
    refusal.u8(static_cast<std::uint8_t>(Kind::Refuse));
    refusal.u64(greeting);
    refusal.u8(static_cast<std::uint8_t>(why));
    return refusal.take();
}

} // namespace

Server::Server(std::unique_ptr<Datagrams> datagrams, std::uint64_t build, std::uint64_t seed,
               std::size_t most_clients)
    : datagrams_(std::move(datagrams)), build_(build), most_clients_(most_clients), chance_(seed) {}

void Server::hello(const Address& from, std::string_view datagram) {
    if (datagram.size() < kHelloLength) {
        return;
    }
    Reader reader(datagram.substr(1));
    const std::uint32_t protocol = reader.u32();
    const std::uint64_t build = reader.u64();
    const std::uint64_t greeting = reader.u64();
    if (protocol != kProtocol || build != build_) {
        datagrams_->send(
            from, refusal_of(greeting, protocol != kProtocol ? Refusal::Protocol : Refusal::Build));
        return;
    }
    // The same hello again is answered as it was.
    const auto known = std::ranges::find_if(clients_, [&](const auto& each) {
        return each.second->address == from && each.second->greeting == greeting;
    });
    if (known != clients_.end()) {
        datagrams_->send(from, welcome_of(greeting, known->first));
        return;
    }
    if (clients_.size() >= most_clients_) {
        datagrams_->send(from, refusal_of(greeting, Refusal::Full));
        return;
    }
    std::uint64_t id = chance_();
    while (id == 0 || clients_.contains(id)) {
        id = chance_();
    }
    clients_.emplace(id, std::make_unique<Client>(Client{
                             .address = from,
                             .greeting = greeting,
                             .made = now_,
                             .connection = Connection(id),
                         }));
    came_.push_back(id);
    datagrams_->send(from, welcome_of(greeting, id));
}

void Server::tick() {
    now_ += 1;
    while (std::optional<std::pair<Address, std::string>> come = datagrams_->receive()) {
        const std::string_view datagram = come->second;
        if (datagram.empty()) {
            continue;
        }
        const auto kind = static_cast<Kind>(datagram.front());
        if (kind == Kind::Hello) {
            hello(come->first, datagram);
        } else if (kind == Kind::Packet && datagram.size() > 9) {
            Reader reader(datagram.substr(1, 8));
            const auto client = clients_.find(reader.u64());
            // Only from where the client said hello: nothing else shows
            // yet that a packet is its own.
            if (client != clients_.end() && client->second->address == come->first) {
                client->second->connection.take(datagram.substr(9), now_);
            }
        }
    }
    for (auto client = clients_.begin(); client != clients_.end();) {
        Connection& connection = client->second->connection;
        // Counted from when it was made, for one never heard from.
        const std::uint64_t heard = std::max(connection.heard_at(), client->second->made);
        if (connection.broken() || now_ > heard + kGoneAfter) {
            went_.push_back(client->first);
            client = clients_.erase(client);
            continue;
        }
        for (const std::string& packet : connection.packets(now_)) {
            datagrams_->send(client->second->address, packet);
        }
        ++client;
    }
}

std::vector<std::uint64_t> Server::came() {
    return std::exchange(came_, {});
}

std::vector<std::uint64_t> Server::went() {
    return std::exchange(went_, {});
}

Connection* Server::connection(std::uint64_t id) {
    const auto client = clients_.find(id);
    return client == clients_.end() ? nullptr : &client->second->connection;
}

Client::Client(std::unique_ptr<Datagrams> datagrams, const Address& server, std::uint64_t build,
               std::uint64_t seed)
    : datagrams_(std::move(datagrams)), server_(server), build_(build),
      greeting_(std::mt19937_64(seed)()) {}

Connection* Client::connection() {
    return connection_ && !gone_ ? &*connection_ : nullptr;
}

// A datagram from the server: its answer to the hello, or a packet of the
// connection.
void Client::hear(std::string_view datagram) {
    const auto kind = static_cast<Kind>(datagram.front());
    Reader reader(datagram.substr(1));
    if (kind == Kind::Welcome && !connection_) {
        const std::uint64_t greeting = reader.u64();
        const std::uint64_t id = reader.u64();
        if (reader.good() && greeting == greeting_ && id != 0) {
            connection_.emplace(id);
            heard_ = now_;
        }
    } else if (kind == Kind::Refuse && !connection_) {
        const std::uint64_t greeting = reader.u64();
        const std::uint8_t why = reader.u8();
        if (reader.good() && greeting == greeting_) {
            refused_ = why >= 1 && why <= 3 ? static_cast<Refusal>(why) : Refusal::Protocol;
        }
    } else if (kind == Kind::Packet && connection_ && datagram.size() > 9 &&
               reader.u64() == connection_->id()) {
        connection_->take(datagram.substr(9), now_);
    }
}

void Client::tick() {
    now_ += 1;
    if (gone_ || refused_ != Refusal::None) {
        return;
    }
    while (std::optional<std::pair<Address, std::string>> come = datagrams_->receive()) {
        if (!come->second.empty() && come->first == server_) {
            hear(come->second);
        }
    }
    if (refused_ != Refusal::None) {
        return;
    }
    const std::uint64_t heard = connection_ ? std::max(connection_->heard_at(), heard_) : 0;
    if (now_ > heard + kGoneAfter || (connection_ && connection_->broken())) {
        gone_ = true;
        return;
    }
    if (!connection_) {
        if (now_ % kHelloEvery == 1) {
            datagrams_->send(server_, hello_of(build_, greeting_));
        }
        return;
    }
    for (const std::string& packet : connection_->packets(now_)) {
        datagrams_->send(server_, packet);
    }
}

} // namespace net
