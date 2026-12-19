#include "net/peer.h"

#include "net/bytes.h"

#include <algorithm>
#include <exception>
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

std::string bye_of(std::uint64_t id) {
    Writer bye;
    bye.u8(static_cast<std::uint8_t>(Kind::Bye));
    bye.u64(id);
    return bye.take();
}

// A goodbye is said this many times, since any of them may be lost.
constexpr int kByes = 3;

// A connection no packet has come on is kept this long, five seconds; and
// no more than this many of them at once, the oldest making way.
constexpr std::uint64_t kUnshownFor = 300;
constexpr std::size_t kMostUnshown = 256;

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

Server::~Server() {
    try {
        for (const auto& [id, client] : clients_) {
            for (int time = 0; client->shown && !client->gone && time < kByes; ++time) {
                datagrams_->send(client->address, bye_of(id));
            }
        }
    } catch (const std::exception&) { // NOLINT(bugprone-empty-catch)
        // A goodbye that cannot be said is one that was lost.
    }
}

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
    const auto shown = static_cast<std::size_t>(std::ranges::count_if(
        clients_, [](const auto& each) { return each.second->shown && !each.second->gone; }));
    if (shown >= most_clients_) {
        datagrams_->send(from, refusal_of(greeting, Refusal::Full));
        return;
    }
    // Those that have shown nothing are not let pile up: the oldest goes.
    if (clients_.size() - shown >= kMostUnshown) {
        auto oldest = clients_.end();
        for (auto each = clients_.begin(); each != clients_.end(); ++each) {
            if (!each->second->shown &&
                (oldest == clients_.end() || each->second->made < oldest->second->made)) {
                oldest = each;
            }
        }
        if (oldest != clients_.end()) {
            clients_.erase(oldest);
        }
    }
    std::uint64_t id = chance_();
    while (id == 0 || clients_.contains(id)) {
        id = chance_();
    }
    clients_.emplace(id, std::make_unique<Client>(Client{
                             .address = from,
                             .greeting = greeting,
                             .made = now_,
                             .shown = false,
                             .gone = false,
                             .connection = Connection(id),
                         }));
    datagrams_->send(from, welcome_of(greeting, id));
}

// A packet of a connection, or a goodbye from it: only from where the
// client said hello, since nothing else shows yet that it is the client's.
void Server::packet(const Address& from, std::string_view datagram, bool bye) {
    Reader reader(datagram.substr(1, 8));
    const std::uint64_t id = reader.u64();
    const auto found = clients_.find(id);
    if (found == clients_.end() || found->second->address != from || found->second->gone) {
        return;
    }
    Client& client = *found->second;
    if (bye) {
        let_go(id, client);
        return;
    }
    if (!client.connection.take(datagram.substr(9), now_)) {
        return;
    }
    if (!client.shown) {
        // It had the answer: it is where it said it was.
        client.shown = true;
        came_.push_back(id);
    }
}

// A client has gone: said so once, to whoever asks, and kept until then.
// One that never showed itself was never there for anyone.
void Server::let_go(std::uint64_t id, Client& client) {
    if (client.gone) {
        return;
    }
    client.gone = true;
    if (client.shown) {
        went_.push_back(id);
    }
}

void Server::receive() {
    now_ += 1;
    while (std::optional<std::pair<Address, std::string>> come = datagrams_->receive()) {
        const std::string_view datagram = come->second;
        if (datagram.empty()) {
            continue;
        }
        const auto kind = static_cast<Kind>(datagram.front());
        if (kind == Kind::Hello) {
            hello(come->first, datagram);
        } else if ((kind == Kind::Packet || kind == Kind::Bye) && datagram.size() >= 9) {
            packet(come->first, datagram, kind == Kind::Bye);
        }
    }
    // Those not heard from for too long have gone: counted from when the
    // connection was made, for one never heard from.
    for (auto each = clients_.begin(); each != clients_.end();) {
        Client& client = *each->second;
        const std::uint64_t heard = std::max(client.connection.heard_at(), client.made);
        const std::uint64_t waited = client.shown ? kGoneAfter : kUnshownFor;
        if (client.connection.broken() || now_ > heard + waited) {
            let_go(each->first, client);
        }
        each = client.gone && !client.shown ? clients_.erase(each) : std::next(each);
    }
}

void Server::send() {
    for (const auto& [id, client] : clients_) {
        if (!client->shown || client->gone) {
            continue;
        }
        for (const std::string& packet : client->connection.packets(now_)) {
            datagrams_->send(client->address, packet);
        }
    }
}

std::vector<std::uint64_t> Server::came() {
    return std::exchange(came_, {});
}

std::vector<std::uint64_t> Server::went() {
    for (const std::uint64_t id : went_) {
        clients_.erase(id);
    }
    return std::exchange(went_, {});
}

Connection* Server::connection(std::uint64_t id) {
    const auto client = clients_.find(id);
    return client == clients_.end() || !client->second->shown ? nullptr
                                                              : &client->second->connection;
}

Client::Client(std::unique_ptr<Datagrams> datagrams, const Address& server, std::uint64_t build,
               std::uint64_t seed)
    : datagrams_(std::move(datagrams)), server_(server), build_(build),
      greeting_(std::mt19937_64(seed)()) {}

Client::~Client() {
    try {
        for (int time = 0; connection_ && !gone_ && time < kByes; ++time) {
            datagrams_->send(server_, bye_of(connection_->id()));
        }
    } catch (const std::exception&) { // NOLINT(bugprone-empty-catch)
        // A goodbye that cannot be said is one that was lost.
    }
}

Connection* Client::connection() {
    return connection_ && !gone_ ? &*connection_ : nullptr;
}

// A datagram: the server's answer to the hello, a packet of the connection,
// or its goodbye.
void Client::hear(const Address& from, std::string_view datagram) {
    const auto kind = static_cast<Kind>(datagram.front());
    Reader reader(datagram.substr(1));
    if (kind == Kind::Welcome && !connection_) {
        // From wherever it comes, if it answers this client's own number:
        // a machine with several addresses may answer from another than
        // the one it was asked at, and that is where it is from then on.
        const std::uint64_t greeting = reader.u64();
        const std::uint64_t id = reader.u64();
        if (reader.good() && greeting == greeting_ && id != 0) {
            server_ = from;
            connection_.emplace(id);
            connection_->say_something();
            heard_ = now_;
        }
    } else if (kind == Kind::Refuse && !connection_) {
        const std::uint64_t greeting = reader.u64();
        const std::uint8_t why = reader.u8();
        if (reader.good() && greeting == greeting_) {
            refused_ = why >= 1 && why <= 3 ? static_cast<Refusal>(why) : Refusal::Protocol;
        }
    } else if (connection_ && from == server_ && datagram.size() >= 9 &&
               reader.u64() == connection_->id()) {
        if (kind == Kind::Packet) {
            connection_->take(datagram.substr(9), now_);
        } else if (kind == Kind::Bye) {
            gone_ = true;
        }
    }
}

void Client::receive() {
    now_ += 1;
    if (gone_ || refused_ != Refusal::None) {
        return;
    }
    while (std::optional<std::pair<Address, std::string>> come = datagrams_->receive()) {
        if (!come->second.empty()) {
            hear(come->first, come->second);
        }
    }
    const std::uint64_t heard = connection_ ? std::max(connection_->heard_at(), heard_) : 0;
    if (now_ > heard + kGoneAfter || (connection_ && connection_->broken())) {
        gone_ = true;
    }
}

void Client::send() {
    if (gone_ || refused_ != Refusal::None) {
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
