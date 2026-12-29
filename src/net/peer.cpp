#include "net/peer.h"

#include "net/bytes.h"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

namespace net {

namespace {

// Hello and finish are sent again this often.
constexpr double kHelloSeconds = 0.25;

// Longer than any answer, so that a forged address cannot be flooded.
constexpr std::size_t kHelloSize = 160;

constexpr int kGoodbyeCount = 3;

// Unfinished handshakes are kept this long, and only this many.
constexpr double kHandshakeSeconds = 5.0;
constexpr std::size_t kMaxHandshakes = 256;

// Each step of a handshake that needs keys takes a quarter of a millisecond, and anyone
// can ask for one. Clients ask again if they are ignored.
constexpr int kKeyStepsPerTick = 4;

// Clients only send small messages.
constexpr ReceiveLimits kLimitsForClients = {.message = 64U << 10U, .early = 256U << 10U};

std::string make_prologue(std::uint64_t build) {
    Writer prologue;
    prologue.write_bytes("ersatsz");
    prologue.write_u32(kProtocol);
    prologue.write_u64(build);
    return prologue.take();
}

std::string make_hello(std::uint64_t build, std::uint64_t hello_id, std::string_view first) {
    Writer hello;
    hello.write_u8(static_cast<std::uint8_t>(DatagramType::Hello));
    hello.write_u32(kProtocol);
    hello.write_u64(build);
    hello.write_u64(hello_id);
    hello.write_bytes(first);
    hello.write_bytes(std::string(kHelloSize - hello.get_size(), '\0'));
    return hello.take();
}

std::string make_welcome(std::uint64_t hello_id, std::uint32_t id, std::string_view second) {
    Writer welcome;
    welcome.write_u8(static_cast<std::uint8_t>(DatagramType::Welcome));
    welcome.write_u64(hello_id);
    welcome.write_u32(id);
    welcome.write_bytes(second);
    return welcome.take();
}

std::string make_finish(std::uint32_t id, std::string_view third) {
    Writer finish;
    finish.write_u8(static_cast<std::uint8_t>(DatagramType::Finish));
    finish.write_u32(id);
    finish.write_bytes(third);
    return finish.take();
}

std::string make_refusal(std::uint64_t hello_id, Refusal reason) {
    Writer refusal;
    refusal.write_u8(static_cast<std::uint8_t>(DatagramType::Refuse));
    refusal.write_u64(hello_id);
    refusal.write_u8(static_cast<std::uint8_t>(reason));
    return refusal.take();
}

} // namespace

Server::Server(std::unique_ptr<Datagrams> datagrams, std::uint64_t build, std::uint64_t seed,
               const KeyPair& own, std::size_t max_clients, std::string_view dictionary)
    : datagrams_(std::move(datagrams)),
      compressor_(dictionary.empty() ? nullptr : std::make_shared<Compressor>(dictionary)),
      build_(build), own_(own), max_clients_(max_clients), chance_(seed) {}

void Server::set_tick_rate(timing::TickRate tick_rate) {
    tick_rate_ = tick_rate;
    for (const auto& [id, client] : clients_) {
        client->connection.set_tick_rate(tick_rate);
    }
}

Server::~Server() {
    try {
        for (const auto& [id, client] : clients_) {
            for (int count = 0; client->connected && !client->disconnected && count < kGoodbyeCount;
                 ++count) {
                datagrams_->send(client->address, client->connection.make_goodbye());
            }
        }
    } catch (const std::exception&) { // NOLINT(bugprone-empty-catch)
    }
}

std::size_t Server::count_connected() const {
    return static_cast<std::size_t>(std::ranges::count_if(clients_, [](const auto& each) {
        return each.second->connected && !each.second->disconnected;
    }));
}

void Server::handle_hello(const Address& from, std::string_view datagram) {
    if (datagram.size() < kHelloSize) {
        return;
    }
    Reader reader(datagram.substr(1));
    const std::uint32_t protocol = reader.read_u32();
    const std::uint64_t build = reader.read_u64();
    const std::uint64_t hello_id = reader.read_u64();
    const std::string_view first = reader.read_bytes(Handshake::kFirstSize);
    if (protocol != kProtocol || build != build_) {
        datagrams_->send(from, make_refusal(hello_id, protocol != kProtocol ? Refusal::Protocol
                                                                            : Refusal::Build));
        return;
    }
    // The same hello gets the same answer.
    const auto known = std::ranges::find_if(clients_, [&](const auto& each) {
        return each.second->address == from && each.second->hello_id == hello_id;
    });
    if (known != clients_.end()) {
        if (!known->second->connected) {
            datagrams_->send(from, known->second->welcome);
        }
        return;
    }
    const std::size_t connected = count_connected();
    if (connected >= max_clients_) {
        datagrams_->send(from, make_refusal(hello_id, Refusal::Full));
        return;
    }
    if (key_steps_left_ == 0) {
        return;
    }
    key_steps_left_ -= 1;
    Handshake handshake(false, own_, generate_random_key(), make_prologue(build_));
    if (!handshake.read(first)) {
        return;
    }
    // Make room by removing the oldest unfinished one.
    if (clients_.size() - connected >= kMaxHandshakes) {
        auto oldest = clients_.end();
        for (auto each = clients_.begin(); each != clients_.end(); ++each) {
            if (!each->second->connected &&
                (oldest == clients_.end() ||
                 each->second->created_at < oldest->second->created_at)) {
                oldest = each;
            }
        }
        if (oldest != clients_.end()) {
            clients_.erase(oldest);
        }
    }
    auto id = static_cast<std::uint32_t>(chance_.get_next());
    while (id == 0 || clients_.contains(id)) {
        id = static_cast<std::uint32_t>(chance_.get_next());
    }
    auto client = std::make_unique<Client>(Client{
        .address = from,
        .hello_id = hello_id,
        .created_at = now_,
        .connected = false,
        .disconnected = false,
        .connection = Connection(id, kLimitsForClients),
        .handshake = std::nullopt,
        .welcome = make_welcome(hello_id, id, handshake.write()),
        .key = {},
    });
    client->connection.set_tick_rate(tick_rate_);
    client->handshake = std::move(handshake);
    datagrams_->send(from, client->welcome);
    clients_.emplace(id, std::move(client));
}

void Server::handle_finish(const Address& from, std::string_view datagram) {
    Reader reader(datagram.substr(1));
    const std::uint64_t id = reader.read_u32();
    const auto found = clients_.find(id);
    // From another address, it could make the server send to someone who never asked.
    if (found == clients_.end() || found->second->connected || found->second->address != from ||
        key_steps_left_ == 0) {
        return;
    }
    key_steps_left_ -= 1;
    Client& client = *found->second;
    // Use a copy, so that a forged message does not spoil the real one.
    std::optional<Handshake> handshake = client.handshake;
    if (!handshake || !handshake->read(reader.read_bytes(reader.count_remaining())) ||
        !handshake->is_done()) {
        return;
    }
    client.connection.set_keys(handshake->make_keys());
    client.connection.set_compressor(compressor_);
    client.key = handshake->get_their_key();
    client.handshake.reset();
    client.welcome.clear();
    // Others may have taken the last places since its hello.
    if (count_connected() >= max_clients_) {
        for (int count = 0; count < kGoodbyeCount; ++count) {
            datagrams_->send(from, client.connection.make_goodbye());
        }
        clients_.erase(found);
        return;
    }
    client.connected = true;
    connected_.push_back(id);
}

void Server::handle_packet(const Address& from, std::string_view datagram) {
    Reader reader(datagram.substr(1, 4));
    const auto found = clients_.find(reader.read_u32());
    if (found == clients_.end() || !found->second->connected || found->second->disconnected) {
        return;
    }
    Client& client = *found->second;
    if (!client.connection.receive(datagram, now_)) {
        return;
    }
    if (client.connection.is_last_newest()) {
        client.address = from;
    }
    if (client.connection.has_peer_left()) {
        drop_client(found->first, client);
    }
}

void Server::drop_client(std::uint64_t id, Client& client) {
    if (client.disconnected) {
        return;
    }
    client.disconnected = true;
    if (client.connected) {
        disconnected_.push_back(id);
    }
}

void Server::receive() {
    now_ += 1;
    key_steps_left_ = kKeyStepsPerTick;
    while (std::optional<std::pair<Address, std::string>> received = datagrams_->receive()) {
        const std::string_view datagram = received->second;
        if (datagram.size() < 9) {
            continue;
        }
        const auto type = static_cast<DatagramType>(datagram.front());
        if (type == DatagramType::Hello) {
            handle_hello(received->first, datagram);
        } else if (type == DatagramType::Finish) {
            handle_finish(received->first, datagram);
        } else if (type == DatagramType::Packet || type == DatagramType::CompressedPacket) {
            handle_packet(received->first, datagram);
        }
    }
    for (auto each = clients_.begin(); each != clients_.end();) {
        Client& client = *each->second;
        const std::uint64_t last_heard =
            std::max(client.connection.get_last_heard(), client.created_at);
        const std::uint64_t timeout =
            tick_rate_.convert_to_ticks(client.connected ? kTimeoutSeconds : kHandshakeSeconds);
        if (client.connection.is_broken() || now_ > last_heard + timeout) {
            drop_client(each->first, client);
        }
        each = client.disconnected && !client.connected ? clients_.erase(each) : std::next(each);
    }
}

void Server::send() {
    for (const auto& [id, client] : clients_) {
        send_to(id, 1);
    }
}

void Server::send_to(std::uint64_t id, std::uint64_t ticks) {
    const auto found = clients_.find(id);
    if (found == clients_.end() || !found->second->connected || found->second->disconnected) {
        return;
    }
    Client& client = *found->second;
    for (const std::string& packet : client.connection.make_packets(now_, ticks)) {
        datagrams_->send(client.address, packet);
    }
}

std::vector<std::uint64_t> Server::take_connected() {
    return std::exchange(connected_, {});
}

std::vector<std::uint64_t> Server::take_disconnected() {
    for (const std::uint64_t id : disconnected_) {
        clients_.erase(id);
    }
    return std::exchange(disconnected_, {});
}

void Server::disconnect(std::uint64_t id) {
    if (const auto client = clients_.find(id); client != clients_.end()) {
        drop_client(id, *client->second);
    }
}

Connection* Server::find_connection(std::uint64_t id) {
    const auto client = clients_.find(id);
    return client == clients_.end() || !client->second->connected ? nullptr
                                                                  : &client->second->connection;
}

std::optional<Key> Server::find_key(std::uint64_t id) const {
    const auto client = clients_.find(id);
    return client == clients_.end() || !client->second->connected
               ? std::nullopt
               : std::optional(client->second->key);
}

Client::Client(std::unique_ptr<Datagrams> datagrams, const Address& server, std::uint64_t build,
               std::uint64_t seed, const KeyPair& own, std::optional<Key> expected,
               std::string_view dictionary)
    : datagrams_(std::move(datagrams)),
      compressor_(dictionary.empty() ? nullptr : std::make_shared<Compressor>(dictionary)),
      server_(server), build_(build), hello_id_(chance::Stream(seed).get_next()),
      handshake_(true, own, generate_random_key(), make_prologue(build)), expected_(expected) {
    hello_datagram_ = make_hello(build_, hello_id_, handshake_.write());
}

Client::~Client() {
    try {
        for (int count = 0; connection_ && !gone_ && count < kGoodbyeCount; ++count) {
            datagrams_->send(server_, connection_->make_goodbye());
        }
    } catch (const std::exception&) { // NOLINT(bugprone-empty-catch)
    }
}

void Client::set_tick_rate(timing::TickRate tick_rate) {
    tick_rate_ = tick_rate;
    if (connection_) {
        connection_->set_tick_rate(tick_rate);
    }
}

Connection* Client::get_connection() {
    return connection_ && !gone_ ? &*connection_ : nullptr;
}

void Client::handle_welcome(const Address& from, std::string_view datagram) {
    Reader reader(datagram.substr(1));
    const std::uint64_t hello_id = reader.read_u64();
    const std::uint32_t id = reader.read_u32();
    if (!reader.is_valid() || hello_id != hello_id_ || id == 0) {
        return;
    }
    // Use a copy, so that a forged answer does not spoil the real one.
    Handshake handshake = handshake_;
    if (!handshake.read(reader.read_bytes(reader.count_remaining()))) {
        return;
    }
    if (expected_ && handshake.get_their_key() != *expected_) {
        refusal_ = Refusal::WrongKey;
        return;
    }
    finish_datagram_ = make_finish(id, handshake.write());
    host_key_ = handshake.get_their_key();
    server_ = from;
    connection_.emplace(id);
    connection_->set_tick_rate(tick_rate_);
    connection_->set_keys(handshake.make_keys());
    connection_->set_compressor(compressor_);
    connection_->request_packet();
    welcomed_at_ = now_;
}

void Client::handle_datagram(const Address& from, std::string_view datagram) {
    const auto type = static_cast<DatagramType>(datagram.front());
    if (type == DatagramType::Welcome && !connection_) {
        handle_welcome(from, datagram);
    } else if (type == DatagramType::Refuse && !connection_) {
        Reader reader(datagram.substr(1));
        const std::uint64_t hello_id = reader.read_u64();
        const std::uint8_t reason = reader.read_u8();
        if (reader.is_valid() && hello_id == hello_id_) {
            refusal_ =
                reason >= 1 && reason <= 3 ? static_cast<Refusal>(reason) : Refusal::Protocol;
        }
    } else if ((type == DatagramType::Packet || type == DatagramType::CompressedPacket) &&
               connection_ && connection_->receive(datagram, now_)) {
        if (connection_->is_last_newest()) {
            server_ = from;
        }
        gone_ = gone_ || connection_->has_peer_left();
    }
}

void Client::receive() {
    now_ += 1;
    if (gone_ || refusal_ != Refusal::None) {
        return;
    }
    while (std::optional<std::pair<Address, std::string>> received = datagrams_->receive()) {
        if (received->second.size() >= 9) {
            handle_datagram(received->first, received->second);
        }
    }
    const std::uint64_t last_heard =
        connection_ ? std::max(connection_->get_last_heard(), welcomed_at_) : 0;
    if (now_ > last_heard + tick_rate_.convert_to_ticks(kTimeoutSeconds) ||
        (connection_ && connection_->is_broken())) {
        gone_ = true;
    }
}

void Client::send() {
    if (gone_ || refusal_ != Refusal::None) {
        return;
    }
    const std::uint64_t interval = tick_rate_.convert_to_ticks(kHelloSeconds);
    if (!connection_) {
        if (now_ % interval == 1) {
            datagrams_->send(server_, hello_datagram_);
        }
        return;
    }
    // A packet from the server shows that it received the finish.
    if (connection_->get_last_heard() == 0 && (now_ - welcomed_at_) % interval == 0) {
        datagrams_->send(server_, finish_datagram_);
    }
    for (const std::string& packet : connection_->make_packets(now_)) {
        datagrams_->send(server_, packet);
    }
}

} // namespace net
