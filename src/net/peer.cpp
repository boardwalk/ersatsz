#include "net/peer.h"

#include "net/bytes.h"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

namespace net {

namespace {

// A hello is said again this often until it is answered: a quarter of a
// second. So is the finish, until the server is heard from.
constexpr std::uint64_t kHelloEvery = 15;

// A hello is as long as the longest answer to it and longer, so that
// nobody can have a server send more than they sent it to somewhere else.
constexpr std::size_t kHelloLength = 160;

// A goodbye is said this many times, since any of them may be lost.
constexpr int kByes = 3;

// A connection whose client has not finished is kept this long, five
// seconds; and no more than this many of them at once, the oldest making
// way.
constexpr std::uint64_t kUnshownFor = 300;
constexpr std::size_t kMostUnshown = 256;

// What both ends know before they agree keys, and must agree on: the
// protocol and the build.
std::string before(std::uint64_t build) {
    Writer known;
    known.bytes("ersatsz");
    known.u32(kProtocol);
    known.u64(build);
    return known.take();
}

std::string hello_of(std::uint64_t build, std::uint64_t greeting, std::string_view first) {
    Writer hello;
    hello.u8(static_cast<std::uint8_t>(Kind::Hello));
    hello.u32(kProtocol);
    hello.u64(build);
    hello.u64(greeting);
    hello.bytes(first);
    hello.bytes(std::string(kHelloLength - hello.size(), '\0'));
    return hello.take();
}

std::string welcome_of(std::uint64_t greeting, std::uint64_t id, std::string_view second) {
    Writer welcome;
    welcome.u8(static_cast<std::uint8_t>(Kind::Welcome));
    welcome.u64(greeting);
    welcome.u64(id);
    welcome.bytes(second);
    return welcome.take();
}

std::string finish_of(std::uint64_t id, std::string_view third) {
    Writer finish;
    finish.u8(static_cast<std::uint8_t>(Kind::Finish));
    finish.u64(id);
    finish.bytes(third);
    return finish.take();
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
               const KeyPair& own, std::size_t most_clients, std::string_view dictionary)
    : datagrams_(std::move(datagrams)),
      packer_(dictionary.empty() ? nullptr : std::make_shared<Packer>(dictionary)), build_(build),
      own_(own), most_clients_(most_clients), chance_(seed) {}

Server::~Server() {
    try {
        for (const auto& [id, client] : clients_) {
            for (int time = 0; client->shown && !client->gone && time < kByes; ++time) {
                datagrams_->send(client->address, client->connection.goodbye());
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
    const std::string_view first = reader.bytes(Handshake::kFirst);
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
        if (!known->second->shown) {
            datagrams_->send(from, known->second->answer);
        }
        return;
    }
    const auto shown = static_cast<std::size_t>(std::ranges::count_if(
        clients_, [](const auto& each) { return each.second->shown && !each.second->gone; }));
    if (shown >= most_clients_) {
        datagrams_->send(from, refusal_of(greeting, Refusal::Full));
        return;
    }
    Handshake agreeing(false, own_, random_key(), before(build_));
    if (!agreeing.read(first)) {
        return;
    }
    // Those that have not finished are not let pile up: the oldest goes.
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
    std::uint64_t id = chance_.next();
    while (id == 0 || clients_.contains(id)) {
        id = chance_.next();
    }
    auto client = std::make_unique<Client>(Client{
        .address = from,
        .greeting = greeting,
        .made = now_,
        .shown = false,
        .gone = false,
        .connection = Connection(id),
        .agreeing = std::nullopt,
        .answer = welcome_of(greeting, id, agreeing.write()),
        .key = {},
    });
    client->agreeing = std::move(agreeing);
    datagrams_->send(from, client->answer);
    clients_.emplace(id, std::move(client));
}

// The last of the three messages: the client had the answer, the two have
// keys nobody else has, and the connection is there.
void Server::finish(const Address& from, std::string_view datagram) {
    Reader reader(datagram.substr(1));
    const std::uint64_t id = reader.u64();
    const auto found = clients_.find(id);
    if (found == clients_.end() || found->second->shown) {
        return;
    }
    Client& client = *found->second;
    // On a copy: one that is not right must not spoil the right one that
    // comes after.
    std::optional<Handshake> agreeing = client.agreeing;
    if (!agreeing || !agreeing->read(reader.bytes(reader.left())) || !agreeing->done()) {
        return;
    }
    client.connection.seal_with(agreeing->keys());
    client.connection.pack_with(packer_);
    client.key = agreeing->theirs();
    client.agreeing.reset();
    client.answer.clear();
    client.address = from;
    client.shown = true;
    came_.push_back(id);
}

// A packet of a connection: the connection's by its seal, wherever it
// comes from, and from there the client is from then on.
void Server::packet(const Address& from, std::string_view datagram) {
    Reader reader(datagram.substr(1, 8));
    const auto found = clients_.find(reader.u64());
    if (found == clients_.end() || !found->second->shown || found->second->gone) {
        return;
    }
    Client& client = *found->second;
    if (!client.connection.take(datagram, now_)) {
        return;
    }
    client.address = from;
    if (client.connection.said_goodbye()) {
        let_go(found->first, client);
    }
}

// A client has gone: said so once, to whoever asks, and kept until then.
// One that never finished was never there for anyone.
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
        if (datagram.size() < 9) {
            continue;
        }
        const auto kind = static_cast<Kind>(datagram.front());
        if (kind == Kind::Hello) {
            hello(come->first, datagram);
        } else if (kind == Kind::Finish) {
            finish(come->first, datagram);
        } else if (kind == Kind::Packet || kind == Kind::Packed) {
            packet(come->first, datagram);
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

std::optional<Key> Server::key_of(std::uint64_t id) const {
    const auto client = clients_.find(id);
    return client == clients_.end() || !client->second->shown ? std::nullopt
                                                              : std::optional(client->second->key);
}

Client::Client(std::unique_ptr<Datagrams> datagrams, const Address& server, std::uint64_t build,
               std::uint64_t seed, const KeyPair& own, std::optional<Key> expected,
               std::string_view dictionary)
    : datagrams_(std::move(datagrams)),
      packer_(dictionary.empty() ? nullptr : std::make_shared<Packer>(dictionary)), server_(server),
      build_(build), greeting_(chance::Stream(seed).next()),
      agreeing_(true, own, random_key(), before(build)), expected_(expected) {
    hello_ = hello_of(build_, greeting_, agreeing_.write());
}

Client::~Client() {
    try {
        for (int time = 0; connection_ && !gone_ && time < kByes; ++time) {
            datagrams_->send(server_, connection_->goodbye());
        }
    } catch (const std::exception&) { // NOLINT(bugprone-empty-catch)
        // A goodbye that cannot be said is one that was lost.
    }
}

Connection* Client::connection() {
    return connection_ && !gone_ ? &*connection_ : nullptr;
}

// The server's answer to the hello: with it the two have their keys. From
// wherever it comes, if it answers this client's own number: a machine
// with several addresses may answer from another than the one it was
// asked at, and that is where it is from then on.
void Client::welcomed(const Address& from, std::string_view datagram) {
    Reader reader(datagram.substr(1));
    const std::uint64_t greeting = reader.u64();
    const std::uint64_t id = reader.u64();
    if (!reader.good() || greeting != greeting_ || id == 0) {
        return;
    }
    // On a copy: an answer that is not the server's must not spoil the
    // server's own, which comes after.
    Handshake agreeing = agreeing_;
    if (!agreeing.read(reader.bytes(reader.left()))) {
        return;
    }
    if (expected_ && agreeing.theirs() != *expected_) {
        refused_ = Refusal::Stranger;
        return;
    }
    finish_ = finish_of(id, agreeing.write());
    host_key_ = agreeing.theirs();
    server_ = from;
    connection_.emplace(id);
    connection_->seal_with(agreeing.keys());
    connection_->pack_with(packer_);
    connection_->say_something();
    heard_ = now_;
}

// A datagram: the server's answer to the hello, or a packet of the
// connection.
void Client::hear(const Address& from, std::string_view datagram) {
    const auto kind = static_cast<Kind>(datagram.front());
    if (kind == Kind::Welcome && !connection_) {
        welcomed(from, datagram);
    } else if (kind == Kind::Refuse && !connection_) {
        Reader reader(datagram.substr(1));
        const std::uint64_t greeting = reader.u64();
        const std::uint8_t why = reader.u8();
        if (reader.good() && greeting == greeting_) {
            refused_ = why >= 1 && why <= 3 ? static_cast<Refusal>(why) : Refusal::Protocol;
        }
    } else if ((kind == Kind::Packet || kind == Kind::Packed) && connection_ &&
               connection_->take(datagram, now_)) {
        // The server's by its seal, wherever it came from.
        server_ = from;
        gone_ = gone_ || connection_->said_goodbye();
    }
}

void Client::receive() {
    now_ += 1;
    if (gone_ || refused_ != Refusal::None) {
        return;
    }
    while (std::optional<std::pair<Address, std::string>> come = datagrams_->receive()) {
        if (come->second.size() >= 9) {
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
            datagrams_->send(server_, hello_);
        }
        return;
    }
    // The finish, until a packet has come from the server: then it had it.
    if (connection_->heard_at() == 0 && (now_ - heard_) % kHelloEvery == 0) {
        datagrams_->send(server_, finish_);
    }
    for (const std::string& packet : connection_->packets(now_)) {
        datagrams_->send(server_, packet);
    }
}

} // namespace net
