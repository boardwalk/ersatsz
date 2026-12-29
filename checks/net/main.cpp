// Checks the transport (src/net) over a made-up network that loses, repeats and
// shuffles packets, and once over real sockets on this machine.

#include "chance/chance.h"
#include "common/check.h"
#include "net/connection.h"
#include "net/datagrams.h"
#include "net/noise.h"
#include "net/peer.h"
#include "net/udp.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <print>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using check::expect;

// The made-up network. Its choices come from a fixed seed, so every run is the
// same.
struct Wires {
    struct Crossing {
        std::uint64_t due = 0;
        net::Address from;
        std::string bytes;
    };

    void send(const net::Address& from, const net::Address& asked, std::string_view bytes) {
        constexpr std::uint64_t kParts = 1000;
        // A machine may be reached at one address and answer from another.
        const auto other = also.find(asked);
        const net::Address to = other == also.end() ? asked : other->second;
        if (chance.get_next() % kParts < loss) {
            return;
        }
        const int times = chance.get_next() % kParts < twice ? 2 : 1;
        std::string carried(bytes);
        // Changes one byte in every `spoil` sealed packets.
        if (spoil > 0 && !carried.empty() && carried.front() == '\x04' && ++packets % spoil == 0) {
            char& middle = carried[carried.size() / 2];
            middle = middle == 'x' ? 'y' : 'x';
            spoiled += 1;
        }
        for (int time = 0; time < times; ++time) {
            const std::uint64_t more = jitter > 0 ? chance.get_next() % (jitter + 1) : 0;
            crossing[to].push_back({.due = now + delay + more, .from = from, .bytes = carried});
        }
    }

    std::optional<std::pair<net::Address, std::string>> receive(const net::Address& at) {
        std::deque<Crossing>& coming = crossing[at];
        const auto due =
            std::ranges::find_if(coming, [&](const Crossing& each) { return each.due <= now; });
        if (due == coming.end()) {
            return std::nullopt;
        }
        std::pair<net::Address, std::string> come(due->from, std::move(due->bytes));
        coming.erase(due);
        return come;
    }

    // `loss` and `twice` are out of a thousand. `delay` is in ticks, and
    // `jitter` is the most that is added to it.
    std::uint64_t loss = 0;
    std::uint64_t twice = 0;
    std::uint64_t delay = 1;
    std::uint64_t jitter = 0;
    std::uint64_t now = 0;
    chance::Stream chance{11};
    std::map<net::Address, std::deque<Crossing>> crossing;
    // Maps an extra address of a machine to its main one.
    std::map<net::Address, net::Address> also;
    // Zero spoils nothing.
    std::uint64_t spoil = 0;
    std::uint64_t packets = 0;
    std::uint64_t spoiled = 0;
};

class End final : public net::Datagrams {
public:
    End(Wires& wires, const net::Address& at) : wires_(wires), at_(at) {}

    void send(const net::Address& to, std::string_view bytes) override {
        wires_.send(at_, to, bytes);
    }
    [[nodiscard]] std::optional<std::pair<net::Address, std::string>> receive() override {
        return wires_.receive(at_);
    }

private:
    Wires& wires_;
    net::Address at_;
};

constexpr net::Address kServerAt{.ip = 1, .port = 7000};

// The same number always gives the same keys.
net::KeyPair make_own_keys(std::uint8_t number) {
    net::Key secret{};
    secret.fill(number);
    return net::make_key_pair(secret);
}
constexpr std::uint64_t kBuild = 0xB111D;

// Starts with its number, so that messages can be told apart.
std::string make_message(int number, std::size_t length) {
    std::string made = std::to_string(number) + ":";
    chance::Stream filler(static_cast<std::uint64_t>(number));
    while (made.size() < length) {
        made.push_back(static_cast<char>(filler.get_next() & 0xFFU));
    }
    return made;
}

void check_sending() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, make_own_keys(1));
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt,
                       kBuild, 2, make_own_keys(2));
    const auto tick = [&] {
        wires.now += 1;
        client.run_tick();
        server.run_tick();
    };
    for (int ticks = 0; ticks < 10; ++ticks) {
        tick();
    }
    const std::vector<std::uint64_t> came = server.take_connected();
    expect(came.size() == 1 && client.get_connection() != nullptr &&
               server.find_connection(came.empty() ? 0 : came.front()) != nullptr &&
               client.get_connection()->get_id() == came.front(),
           "a client says hello and the server creates a connection");
    if (came.size() != 1 || client.get_connection() == nullptr) {
        return;
    }
    net::Connection& up = *client.get_connection();
    net::Connection& down = *server.find_connection(came.front());

    wires.loss = 200;
    wires.twice = 100;
    wires.jitter = 5;
    std::vector<std::string> sent_up;
    std::vector<std::string> sent_down;
    for (int number = 0; number < 200; ++number) {
        sent_up.push_back(make_message(number, static_cast<std::size_t>(number) * 17));
        up.send(sent_up.back());
    }
    for (int number = 0; number < 50; ++number) {
        // One of these is 200 kB, far more than a packet.
        const std::size_t length = number == 7 ? 200'000 : static_cast<std::size_t>(number) * 40;
        sent_down.push_back(make_message(1000 + number, length));
        down.send(sent_down.back());
    }
    std::vector<std::string> got_up;
    std::vector<std::string> got_down;
    std::map<std::string, int> loose_got;
    int loose_sent = 0;
    for (int ticks = 0; ticks < 3000 && (got_up.size() < sent_up.size() ||
                                         got_down.size() < sent_down.size() || ticks < 400);
         ++ticks) {
        if (ticks < 300) {
            up.send_loose(make_message(5000 + ticks, 100));
            loose_sent += 1;
        }
        tick();
        got_up.append_range(std::views::as_rvalue(down.take_messages()));
        got_down.append_range(std::views::as_rvalue(up.take_messages()));
        for (const std::string& loose : down.take_loose_messages()) {
            loose_got[loose] += 1;
        }
    }
    expect(got_up == sent_up && got_down == sent_down,
           "ordered messages arrive once, whole and in order, with a fifth of the packets lost");
    expect(up.get_stats().pieces_resent > 50 && up.is_all_confirmed() && down.is_all_confirmed(),
           "lost pieces are sent again until all of them are confirmed");
    const bool once = std::ranges::all_of(loose_got, [](const auto& each) {
        return each.second == 1 && each.first == make_message(std::stoi(each.first), 100);
    });
    expect(once && loose_got.size() > 200 &&
               loose_got.size() < static_cast<std::size_t>(loose_sent),
           "loose messages arrive whole, and at most once");
    up.send_loose(std::string(5000, 'x'));
    expect(up.get_stats().messages_dropped == 1,
           "a loose message too long for a packet is not sent");
    // Too many loose messages at once. Only the newest are sent.
    for (int number = 0; number < 1000; ++number) {
        up.send_loose(make_message(9000 + number, 100));
    }
    wires.loss = 0;
    wires.twice = 0;
    std::vector<std::string> flood;
    for (int ticks = 0; ticks < 30; ++ticks) {
        tick();
        flood.append_range(std::views::as_rvalue(down.take_loose_messages()));
    }
    expect(up.get_stats().messages_dropped > 900 && flood.size() <= 80 &&
               std::ranges::find(flood, make_message(9999, 100)) != flood.end() &&
               std::ranges::find(flood, make_message(9000, 100)) == flood.end(),
           "when there are too many loose messages, the newest are sent and the oldest dropped");
    up.send(std::string(100'000, 'x'));
    std::vector<std::uint64_t> went;
    for (int ticks = 0; ticks < 60; ++ticks) {
        tick();
        went.append_range(server.take_disconnected());
    }
    expect(went == came, "a client that sends a message much larger than the game's is dropped");
}

void check_refusing() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, make_own_keys(1), 1);
    net::Client other_build(std::make_unique<End>(wires, net::Address{.ip = 3, .port = 9}),
                            kServerAt, kBuild + 1, 3, make_own_keys(3));
    net::Client first(std::make_unique<End>(wires, net::Address{.ip = 4, .port = 9}), kServerAt,
                      kBuild, 4, make_own_keys(4));
    net::Client second(std::make_unique<End>(wires, net::Address{.ip = 5, .port = 9}), kServerAt,
                       kBuild, 5, make_own_keys(5));
    // Sends an empty packet, noise, and a packet of an unknown connection.
    End stranger(wires, net::Address{.ip = 6, .port = 9});
    stranger.send(kServerAt, "");
    stranger.send(kServerAt, std::string(300, '\x01'));
    stranger.send(kServerAt, std::string(40, '\x04'));
    for (int ticks = 0; ticks < 10; ++ticks) {
        wires.now += 1;
        other_build.run_tick();
        first.run_tick();
        server.run_tick();
    }
    for (int ticks = 0; ticks < 40; ++ticks) {
        wires.now += 1;
        second.run_tick();
        first.run_tick();
        server.run_tick();
    }
    expect(other_build.get_refusal() == net::Refusal::Build &&
               other_build.get_connection() == nullptr,
           "a client of another build is refused, and told why");
    expect(first.get_connection() != nullptr && second.get_refusal() == net::Refusal::Full &&
               server.take_connected().size() == 1,
           "a full server refuses the next client");
    if (first.get_connection() == nullptr) {
        return;
    }
    // A packet of the first client's connection, sent from another address, is
    // refused.
    const std::uint32_t id = first.get_connection()->get_id();
    net::Connection thief(id);
    thief.send("not from the client");
    for (const std::string& packet : thief.make_packets(1)) {
        stranger.send(kServerAt, packet);
    }
    for (int ticks = 0; ticks < 10; ++ticks) {
        wires.now += 1;
        first.run_tick();
        server.run_tick();
    }
    expect(server.find_connection(id) != nullptr &&
               server.find_connection(id)->take_messages().empty(),
           "a packet from another address is not accepted as the client's");
}

// Both say hello before either has finished connecting.
void check_last_place() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, make_own_keys(1), 1);
    net::Client first(std::make_unique<End>(wires, net::Address{.ip = 4, .port = 9}), kServerAt,
                      kBuild, 4, make_own_keys(4));
    net::Client second(std::make_unique<End>(wires, net::Address{.ip = 5, .port = 9}), kServerAt,
                       kBuild, 5, make_own_keys(5));
    std::size_t came = 0;
    for (int ticks = 0; ticks < 60; ++ticks) {
        wires.now += 1;
        first.run_tick();
        second.run_tick();
        server.run_tick();
        came += server.take_connected().size();
    }
    expect(came == 1 && first.is_gone() != second.is_gone(),
           "only one of two clients gets the last place, and the other is told to leave");
}

// Makes a packet for a connection that is not sealed.
std::string make_packet(std::uint32_t id, std::uint32_t number, std::string_view frames) {
    net::Writer head;
    head.write_u8(static_cast<std::uint8_t>(net::DatagramType::Packet));
    head.write_u32(id);
    head.write_u32(number);
    return head.take() + std::string(frames) + std::string(16, '\0');
}

std::string make_stream_frame(std::uint64_t from, std::string_view bytes) {
    net::Writer frame;
    frame.write_u8(2);
    frame.write_u64(from);
    frame.write_u16(static_cast<std::uint16_t>(bytes.size()));
    frame.write_bytes(bytes);
    return frame.take();
}

// For packets that are not sealed.
bool has_stream_start(std::string_view packet) {
    net::Reader frames(packet.substr(9, packet.size() - 9 - 16));
    while (frames.count_remaining() > 0 && frames.is_valid()) {
        const std::uint8_t frame = frames.read_u8();
        if (frame == 1) {
            static_cast<void>(frames.read_bytes(12));
        } else if (frame == 2) {
            const std::uint64_t from = frames.read_u64();
            static_cast<void>(frames.read_bytes(frames.read_u16()));
            if (from == 0) {
                return true;
            }
        } else {
            static_cast<void>(frames.read_bytes(frames.read_u16()));
        }
    }
    return false;
}

// An end keeps a limited amount that arrives early. It must not confirm what it
// did not keep, or the sender would never send it again.
void check_stream_limits() {
    constexpr std::uint32_t kId = 7;
    net::Connection flooded(kId);
    std::uint32_t number = 0;
    for (std::uint64_t each = 0; each < 20000; ++each) {
        flooded.receive(
            make_packet(kId, ++number, make_stream_frame(1'000'000 + (each * 70'000), "")), 1);
        flooded.receive(make_packet(kId, ++number, make_stream_frame((1ULL << 40U) + each, "x")),
                        1);
    }
    const std::uint64_t far = flooded.get_stats().pieces_refused;
    for (std::uint64_t each = 0; each < 20000; ++each) {
        flooded.receive(make_packet(kId, ++number, make_stream_frame(2 + (each * 2), "x")), 1);
    }
    expect(far == 20000 && flooded.count_early_pieces() == 8192 &&
               flooded.get_stats().pieces_refused == 20000 + (20000 - 8192),
           "empty pieces, pieces too far ahead and too many small pieces are dropped");
    // The end of the message comes first, cut short and then whole.
    net::Connection pieced(kId);
    net::Writer stream;
    stream.write_u32(14);
    stream.write_bytes("fourteen bytes");
    const std::string bytes = stream.take();
    pieced.receive(
        make_packet(kId, 1, make_stream_frame(10, std::string_view(bytes).substr(10, 2))), 1);
    pieced.receive(make_packet(kId, 2, make_stream_frame(10, std::string_view(bytes).substr(10))),
                   1);
    pieced.receive(make_packet(kId, 3, make_stream_frame(0, std::string_view(bytes).substr(0, 10))),
                   1);
    const std::vector<std::string> whole = pieced.take_messages();
    expect(whole.size() == 1 && whole.front() == "fourteen bytes" &&
               pieced.count_early_pieces() == 0,
           "the longer of two pieces that start at the same place is kept");
    net::Connection from(kId);
    net::Connection to(kId);
    // More than is kept early, and its start is lost for a long time.
    const std::string much(std::size_t{5} << 20U, 'm');
    from.send(much);
    std::vector<std::string> came;
    std::uint64_t now = 0;
    for (; now < 6000 && came.empty(); ++now) {
        for (const std::string& packet : from.make_packets(now)) {
            if (now >= 400 || !has_stream_start(packet)) {
                to.receive(packet, now);
            }
        }
        for (const std::string& packet : to.make_packets(now)) {
            from.receive(packet, now);
        }
        came = to.take_messages();
    }
    expect(came.size() == 1 && came.front() == much && to.get_stats().pieces_refused > 0 &&
               to.count_early_pieces() == 0,
           "a stream that ran too far ahead continues when the missing piece arrives");
}

// An acknowledgement names 65 packets, but more may arrive before it is sent.
void check_long_bursts() {
    net::Connection from(7);
    net::Connection to(7);
    from.send(std::string(300'000, 'x'));
    std::vector<std::string> coming;
    std::vector<std::string> came;
    for (std::uint64_t now = 1; now <= 60 && came.empty(); ++now) {
        coming.append_range(from.make_packets(now, 6));
        // Reads only every second time.
        if (now % 2 == 0) {
            for (const std::string& packet : coming) {
                to.receive(packet, now);
            }
            coming.clear();
            for (const std::string& packet : to.make_packets(now)) {
                from.receive(packet, now);
            }
            came = to.take_messages();
        }
    }
    expect(came.size() == 1 && from.is_all_confirmed() && from.get_stats().pieces_resent == 0,
           "every packet of a long burst is acknowledged");
}

// Each loss makes the wait longer, but not for long after the network is back.
void check_outage() {
    net::Connection from(7);
    net::Connection to(7);
    std::uint64_t arrived = 0;
    constexpr std::uint64_t kBack = 300;
    for (std::uint64_t now = 1; now < 900 && arrived == 0; ++now) {
        if (now == 60) {
            from.send("in order");
        }
        from.send_loose("a tick");
        for (const std::string& packet : from.make_packets(now)) {
            if (now < 60 || now >= kBack) {
                to.receive(packet, now);
            }
        }
        for (const std::string& packet : to.make_packets(now)) {
            from.receive(packet, now);
        }
        arrived = to.take_messages().empty() ? 0 : now;
    }
    expect(arrived >= kBack && arrived < kBack + 20,
           "what was lost while the network was down is sent soon after it is back");
}

// Sends a message both ways for forty ticks. Returns if every one arrived
// whole, and the bytes it took.
std::pair<bool, std::uint64_t> send_repeatedly(const std::string& message,
                                               const std::string& dictionary, bool packs) {
    constexpr std::uint32_t kId = 9;
    net::Connection from(kId);
    net::Connection to(kId);
    if (packs) {
        const auto shared = std::make_shared<net::Compressor>(dictionary);
        from.set_compressor(shared);
        to.set_compressor(shared);
    }
    std::vector<std::string> came;
    for (std::uint64_t now = 1; now <= 40; ++now) {
        from.send(message);
        from.send_loose(message);
        for (const std::string& packet : from.make_packets(now)) {
            to.receive(packet, now);
        }
        for (const std::string& packet : to.make_packets(now)) {
            from.receive(packet, now);
        }
        came.append_range(std::views::as_rvalue(to.take_messages()));
        came.append_range(std::views::as_rvalue(to.take_loose_messages()));
    }
    const bool all = came.size() == 80 && std::ranges::all_of(came, [&](const std::string& each) {
                         return each == message;
                     });
    return {all, from.get_stats().bytes_sent};
}

void check_packing() {
    const std::string dictionary = "a message of the usual kind, with its usual names: ";
    net::Compressor packer(dictionary);
    const std::string usual = "a message of the usual kind, with its usual names: 42";
    const std::optional<std::string> packed = packer.compress(usual);
    // Random bytes do not compress.
    std::string noise(200, '\0');
    std::uint64_t state = 11;
    for (char& each : noise) {
        state = (state * 6364136223846793005ULL) + 1442695040888963407ULL;
        each = static_cast<char>(state >> 56U);
    }
    expect(packed && packed->size() < usual.size() / 2 &&
               packer.decompress(*packed, 100) == usual && !packer.compress(noise) &&
               !packer.decompress(noise, 4096),
           "data like the dictionary compresses to less than half and back, other data is not "
           "compressed, and uncompressed data is refused");
    const std::optional<std::string> much = packer.compress(std::string(100'000, 'z'));
    expect(much && much->size() < 100 && !packer.decompress(*much, 1200) &&
               packer.decompress(*much, 100'000).has_value(),
           "data that would decompress to more than the limit is refused");
    const auto [plain_came, plain_bytes] = send_repeatedly(usual, dictionary, false);
    const auto [packed_came, packed_bytes] = send_repeatedly(usual, dictionary, true);
    expect(plain_came && packed_came && packed_bytes * 2 < plain_bytes,
           "two ends that compress carry the same messages in less than half the bytes");
    // A large message is compressed before it is cut into pieces.
    std::string large;
    for (int number = 0; number < 5000; ++number) {
        large += usual + std::to_string(number);
    }
    const auto shared = std::make_shared<net::Compressor>(dictionary);
    net::Connection from(8);
    net::Connection to(8);
    net::Connection small(8, {.message = 64U << 10U, .early = 256U << 10U});
    for (net::Connection* each : {&from, &to, &small}) {
        each->set_compressor(shared);
    }
    from.send(large);
    for (const std::string& packet : from.make_packets(1, 20)) {
        to.receive(packet, 1);
        small.receive(packet, 1);
    }
    expect(to.take_messages() == std::vector{large} &&
               from.get_stats().bytes_sent * 8 < large.size(),
           "a large message is compressed as a whole, and arrives as it was");
    expect(small.is_broken() && small.take_messages().empty(),
           "a message that would become larger than the limit is refused");
    // An end with no compressor must refuse a compressed packet.
    net::Connection packs(7);
    packs.set_compressor(std::make_shared<net::Compressor>(dictionary));
    net::Connection plain(7);
    packs.send(usual);
    bool taken = false;
    for (const std::string& packet : packs.make_packets(1)) {
        taken = plain.receive(packet, 1) || taken;
    }
    expect(!taken && plain.take_messages().empty(),
           "an end without compression refuses a compressed packet");
}

void check_timeouts() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, make_own_keys(1));
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt,
                       kBuild, 2, make_own_keys(2));
    net::Client nobody(std::make_unique<End>(wires, net::Address{.ip = 7, .port = 9}),
                       net::Address{.ip = 99, .port = 1}, kBuild, 7, make_own_keys(7));
    for (int ticks = 0; ticks < 300; ++ticks) {
        wires.now += 1;
        client.run_tick();
        nobody.run_tick();
        server.run_tick();
    }
    const std::vector<std::uint64_t> came = server.take_connected();
    expect(came.size() == 1 && client.get_connection() != nullptr && !client.is_gone() &&
               server.take_disconnected().empty() && !nobody.is_gone(),
           "an idle connection stays open");
    std::size_t went = 0;
    for (int ticks = 0; ticks < 700; ++ticks) {
        wires.now += 1;
        nobody.run_tick();
        server.run_tick();
        went += server.take_disconnected().size();
    }
    expect(went == 1 && !came.empty() && server.find_connection(came.front()) == nullptr,
           "a server drops a client after ten seconds without a packet");
    expect(nobody.is_gone() && nobody.get_connection() == nullptr,
           "a client gives up on a server that never answers");
}

// Someone who sees the packets of a client sends copies of them from elsewhere.
void check_copied_packets() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, make_own_keys(1));
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt,
                       kBuild, 2, make_own_keys(2));
    const net::Address stranger{.ip = 6, .port = 9};
    const auto tick = [&] {
        wires.now += 1;
        client.run_tick();
        server.run_tick();
    };
    // The finish goes out with the next tick of the server.
    std::string finish;
    std::size_t connected = 0;
    for (int ticks = 0; ticks < 10 && finish.empty(); ++ticks) {
        wires.now += 1;
        client.run_tick();
        for (Wires::Crossing& each : wires.crossing[kServerAt]) {
            if (each.bytes.front() == static_cast<char>(net::DatagramType::Finish)) {
                finish = each.bytes;
                each.from = stranger;
            }
        }
        server.run_tick();
        connected += server.take_connected().size();
    }
    wires.now += 1;
    server.run_tick();
    connected += server.take_connected().size();
    expect(!finish.empty() && connected == 0,
           "a handshake can only be finished from the address where it began");
    for (int ticks = 0; ticks < 60; ++ticks) {
        tick();
    }
    if (client.get_connection() == nullptr || server.take_connected().size() != 1) {
        expect(false, "the client connects when it sends its finish again");
        return;
    }
    client.get_connection()->send("one");
    client.run_tick();
    const std::string copy = wires.crossing[kServerAt].back().bytes;
    for (int ticks = 0; ticks < 10; ++ticks) {
        tick();
    }
    wires.crossing[stranger].clear();
    wires.send(stranger, kServerAt, copy);
    client.get_connection()->send("two");
    server.run_tick();
    for (int ticks = 0; ticks < 5; ++ticks) {
        wires.now += 1;
        server.find_connection(client.get_connection()->get_id())->send("answer");
        server.run_tick();
    }
    expect(wires.crossing[stranger].empty(), "a copy of a packet does not move a connection");
}

// Without a limit, a client could fill the server's memory.
void check_unconfirmed_limit() {
    net::Connection server(7);
    const std::string message(std::size_t{1} << 20U, 'x');
    for (int number = 0; number < 30; ++number) {
        server.send(message);
    }
    const bool worked = !server.is_broken();
    for (int number = 0; number < 3; ++number) {
        server.send(message);
    }
    expect(worked && server.is_broken(),
           "a connection breaks when the other end leaves too much unconfirmed");
}

std::string make_hello(char id) {
    std::string hello;
    hello.push_back(static_cast<char>(net::DatagramType::Hello));
    hello.append({static_cast<char>(net::kProtocol), 0, 0, 0});
    for (int part = 0; part < 8; ++part) {
        hello.push_back(static_cast<char>((kBuild >> (8U * static_cast<unsigned>(part))) & 0xFFU));
    }
    hello.append(8, id);
    hello.append(32, '\x09');
    hello.resize(160, '\0');
    return hello;
}

// Each hello costs the server much more than its sender.
void check_many_hellos() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, make_own_keys(1));
    const net::Address stranger{.ip = 50, .port = 9};
    for (int number = 0; number < 100; ++number) {
        wires.send(stranger, kServerAt, make_hello(static_cast<char>(number)));
    }
    wires.now += 1;
    server.run_tick();
    expect(wires.crossing[stranger].size() == 4,
           "a server answers only a few of many hellos in a tick");
}

void check_forged_hello() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, make_own_keys(1));
    // A client's hello from an address that never hears the answer.
    const net::Address forged{.ip = 50, .port = 9};
    const std::string hello = make_hello('\x07');
    wires.send(forged, kServerAt, hello);
    for (int ticks = 0; ticks < 400; ++ticks) {
        wires.now += 1;
        server.run_tick();
    }
    expect(server.take_connected().empty() && wires.crossing[forged].size() == 1 &&
               wires.crossing[forged].front().bytes.size() <= hello.size(),
           "a hello from an address that never answers gets one answer, no longer than itself, and "
           "no connection");

    auto client = std::make_unique<net::Client>(
        std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt, kBuild, 2,
        make_own_keys(2));
    std::vector<std::uint64_t> came;
    for (int ticks = 0; ticks < 10; ++ticks) {
        wires.now += 1;
        client->run_tick();
        server.run_tick();
        came.append_range(server.take_connected());
    }
    client.reset();
    std::vector<std::uint64_t> went;
    for (int ticks = 0; ticks < 5; ++ticks) {
        wires.now += 1;
        server.run_tick();
        went.append_range(server.take_disconnected());
    }
    expect(came.size() == 1 && went == came && server.find_connection(came.front()) == nullptr,
           "a client that says goodbye is gone at once");
}

void check_sealing() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, make_own_keys(1));
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt,
                       kBuild, 2, make_own_keys(2), make_own_keys(1).public_key);
    net::Client wary(std::make_unique<End>(wires, net::Address{.ip = 3, .port = 9}), kServerAt,
                     kBuild, 3, make_own_keys(3), make_own_keys(9).public_key);
    std::uint64_t id = 0;
    for (int ticks = 0; ticks < 40; ++ticks) {
        wires.now += 1;
        client.run_tick();
        wary.run_tick();
        server.run_tick();
        for (const std::uint64_t each : server.take_connected()) {
            id = each;
        }
    }
    expect(client.get_connection() != nullptr &&
               server.find_key(id) == make_own_keys(2).public_key &&
               client.get_host_key() == make_own_keys(1).public_key,
           "each end knows the other's public key");
    expect(wary.get_refusal() == net::Refusal::WrongKey && wary.get_connection() == nullptr,
           "a client that expects another key does not connect");
    if (client.get_connection() == nullptr || server.find_connection(id) == nullptr) {
        return;
    }
    wires.spoil = 2;
    std::vector<std::string> sent;
    std::vector<std::string> got;
    for (int number = 0; number < 30; ++number) {
        sent.push_back(make_message(number, 2000));
        client.get_connection()->send(sent.back());
    }
    for (int ticks = 0; ticks < 600 && got.size() < sent.size(); ++ticks) {
        wires.now += 1;
        client.run_tick();
        server.run_tick();
        got.append_range(std::views::as_rvalue(server.find_connection(id)->take_messages()));
    }
    expect(got == sent && wires.spoiled > 20 && !server.find_connection(id)->is_broken(),
           "a packet changed on the way is refused, and its contents are sent again");
}

void check_slow_and_moved_host() {
    Wires wires;
    wires.delay = 40;
    const net::Address asked_at{.ip = 77, .port = 7000};
    wires.also[asked_at] = kServerAt;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, make_own_keys(1));
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), asked_at,
                       kBuild, 2, make_own_keys(2));
    std::vector<std::string> sent;
    std::vector<std::string> got;
    std::uint64_t id = 0;
    for (int ticks = 0;
         ticks < 3000 && (got.size() < 20 || !client.get_connection()->is_all_confirmed());
         ++ticks) {
        wires.now += 1;
        client.run_tick();
        server.run_tick();
        for (const std::uint64_t each : server.take_connected()) {
            id = each;
        }
        if (net::Connection* connection = client.get_connection();
            connection != nullptr && sent.empty()) {
            for (int number = 0; number < 20; ++number) {
                sent.push_back(make_message(number, 3000));
                connection->send(sent.back());
            }
        }
        if (net::Connection* connection = server.find_connection(id)) {
            got.append_range(std::views::as_rvalue(connection->take_messages()));
        }
        if (ticks > 200 && client.get_connection() == nullptr) {
            break;
        }
    }
    expect(client.get_connection() != nullptr && got == sent && !sent.empty(),
           "a host that answers from another address is still found");
    expect(client.get_connection() != nullptr && client.get_connection()->is_all_confirmed() &&
               client.get_connection()->get_stats().pieces_resent < 400 && wires.now < 2000,
           "late answers still count, and the wait gets longer to allow for them");
}

// A published example of the handshake, in hexadecimal, from the cacophony
// library (github.com/haskell-cryptography/cacophony, vectors/cacophony.txt).
constexpr std::string_view kBefore = "4a6f686e2047616c74";
constexpr std::string_view kBeginnerOwn =
    "e61ef9919cde45dd5f82166404bd08e38bceb5dfdfded0a34c8df7ed542214d1";
constexpr std::string_view kBeginnerPassing =
    "893e28b9dc6ca8d611ab664754b8ceb7bac5117349a4439a6b0569da977c464a";
constexpr std::string_view kAnswererOwn =
    "4a3acbfdb163dec651dfa3194dece676d437029c62a408b4c5ea9114246e4893";
constexpr std::string_view kAnswererPassing =
    "bbdb4cdbd309f1a1f2e1456967fe288cadd6f712d65dc7b7793d5e63da6b375b";
constexpr std::string_view kExchangeHash =
    "8cf47d7b3cb5804c0109d48e8bcdbee2cbb65687d8ea2c92994ca361fb86151ad93627b98936cbb32de56e8abb21de"
    "f3925011ac3e35db9cbeea73ab9a4392c2";
// The contents of the first five messages, and below them the messages as sent.
constexpr std::array<std::string_view, 5> kCarried = {
    "4c756477696720766f6e204d69736573",
    "4d757272617920526f746862617264",
    "462e20412e20486179656b",
    "4361726c204d656e676572",
    "4a65616e2d426170746973746520536179",
};
constexpr std::array<std::string_view, 5> kSent = {
    "ca35def5ae56cec33dc2036731ab14896bc4c75dbb07a61f879f8e3afa4c79444c756477696720766f6e204d697365"
    "73",
    "95ebc60d2b1fa672c1f46a8aa265ef51bfe38e7ccb39ec5be34069f1448088430505b6745ce64a5f33f0e8e3b83f11"
    "ce8802bca507f4f2d8b564dbe277e1966116e132faa2dfd70b8b077b9f94b913df5056ae1319469b824a98d54bbaa8"
    "2c325595587064f978c4b6d104f7596e6f",
    "99579e1c1ee15e422a57ddd6b16d37087b17558e8369c18991b4b2ca3a824abf904cdcf5458b5431a75af034ca9e9b"
    "982de039eaaf156775e2d580cd4e5ebae89c3f8cb2594b556d8a8169",
    "fc56eea290b3f3a21aac0c70cd5787b5ee99be37d2f4d751329b55",
    "bb31c9da10d5639a4cdb88a12f5c61de41bbc7df09bf75d94f8184fe4157f5c68f",
};

std::string read_hex(std::string_view letters) {
    std::string bytes;
    for (std::size_t at = 0; at + 1 < letters.size(); at += 2) {
        bytes.push_back(
            static_cast<char>(std::stoi(std::string(letters.substr(at, 2)), nullptr, 16)));
    }
    return bytes;
}

net::Key read_key(std::string_view letters) {
    return net::parse_key(letters).value_or(net::Key{});
}

void check_key_exchange() {
    net::Handshake beginner(true, net::make_key_pair(read_key(kBeginnerOwn)),
                            read_key(kBeginnerPassing), read_hex(kBefore));
    net::Handshake answerer(false, net::make_key_pair(read_key(kAnswererOwn)),
                            read_key(kAnswererPassing), read_hex(kBefore));
    bool same = true;
    for (std::size_t step = 0; step < 3; ++step) {
        net::Handshake& writes = step % 2 == 0 ? beginner : answerer;
        net::Handshake& reads = step % 2 == 0 ? answerer : beginner;
        const std::string message = writes.write(read_hex(kCarried.at(step)));
        same = same && message == read_hex(kSent.at(step)) &&
               reads.read(message) == read_hex(kCarried.at(step));
    }
    const net::Handshake::Keys begun = beginner.make_keys();
    const net::Handshake::Keys answered = answerer.make_keys();
    expect(same && beginner.is_done() && answerer.is_done() &&
               std::string(beginner.get_hash().begin(), beginner.get_hash().end()) ==
                   read_hex(kExchangeHash) &&
               beginner.get_hash() == answerer.get_hash(),
           "the three handshake messages match the published example exactly");
    expect(beginner.get_their_key() == net::make_key_pair(read_key(kAnswererOwn)).public_key &&
               answerer.get_their_key() == net::make_key_pair(read_key(kBeginnerOwn)).public_key &&
               begun.sending == answered.receiving && begun.receiving == answered.sending,
           "each end has the other's public key and the two session keys");
    // The example's fourth and fifth messages, each the first one sealed with
    // its key.
    expect(net::seal(answered.sending, 0, {}, read_hex(kCarried.at(3))) == read_hex(kSent.at(3)) &&
               net::seal(begun.sending, 0, {}, read_hex(kCarried.at(4))) == read_hex(kSent.at(4)),
           "messages sealed with the session keys match the example");
    const std::string sealed = net::seal(begun.sending, 7, "beside", "some bytes");
    std::string changed = sealed;
    changed[3] = changed[3] == 'x' ? 'y' : 'x';
    expect(net::unseal(answered.receiving, 7, "beside", sealed) == "some bytes" &&
               !net::unseal(answered.receiving, 8, "beside", sealed) &&
               !net::unseal(answered.receiving, 7, "other", sealed) &&
               !net::unseal(answered.sending, 7, "beside", sealed) &&
               !net::unseal(answered.receiving, 7, "beside", changed),
           "sealed data opens only whole, with its key, its number and its extra data");
    // The two ends start from different data, so the second message is refused.
    net::Handshake again(true, net::make_key_pair(read_key(kBeginnerOwn)),
                         read_key(kBeginnerPassing), read_hex(kBefore));
    net::Handshake other(false, net::make_key_pair(read_key(kAnswererOwn)),
                         read_key(kAnswererPassing), "something else beforehand");
    const std::optional<std::string> first = other.read(again.write());
    expect(first.has_value() && !again.read(other.write()) && !again.is_done(),
           "a handshake fails if the two ends do not agree on the earlier data");
    const net::Key made = net::generate_random_key();
    expect(net::parse_key(net::format_key(made) + "\r\n") == made && !net::parse_key("not a key") &&
               net::generate_random_key() != made,
           "a key is written and read back, and random keys differ");
}

void check_sockets() {
    const net::Address here{.ip = net::kLocalhost, .port = 0};
    auto listening = net::open_udp(here);
    auto calling = net::open_udp(here);
    expect(listening && calling, "sockets are opened on this machine");
    if (!listening || !calling) {
        std::println("  {}", (listening ? calling : listening).error());
        return;
    }
    const std::optional<net::Address> at = net::find_address("127.0.0.1", (*listening)->get_port());
    expect(at && at->ip == net::kLocalhost && at->port == (*listening)->get_port(),
           "a written address is resolved");
    if (!at) {
        return;
    }
    net::Server server(std::move(*listening), kBuild, 1, make_own_keys(1));
    net::Client client(std::move(*calling), *at, kBuild, 2, make_own_keys(2));
    std::vector<std::string> got;
    std::uint64_t id = 0;
    bool sent = false;
    for (int ticks = 0; ticks < 2000 && got.size() < 20; ++ticks) {
        client.run_tick();
        server.run_tick();
        for (const std::uint64_t each : server.take_connected()) {
            id = each;
        }
        if (net::Connection* connection = client.get_connection(); connection != nullptr && !sent) {
            sent = true;
            for (int number = 0; number < 20; ++number) {
                connection->send(make_message(number, static_cast<std::size_t>(number) * 300));
            }
        }
        if (net::Connection* connection = server.find_connection(id)) {
            got.append_range(std::views::as_rvalue(connection->take_messages()));
        }
    }
    bool same = got.size() == 20;
    for (std::size_t number = 0; same && number < got.size(); ++number) {
        same = got[number] == make_message(static_cast<int>(number), number * 300);
    }
    expect(same, "two ends connect over real sockets, and send messages in order");
}

} // namespace

int main() {
    return check::run_checks([] {
        check_sending();
        check_refusing();
        check_last_place();
        check_stream_limits();
        check_long_bursts();
        check_outage();
        check_packing();
        check_timeouts();
        check_copied_packets();
        check_unconfirmed_limit();
        check_many_hellos();
        check_forged_hello();
        check_sealing();
        check_slow_and_moved_host();
        check_key_exchange();
        check_sockets();
        return check::print_summary("ersatsz-netcheck");
    });
}
