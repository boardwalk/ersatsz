// Checks the transport (src/net): that two ends find each other, that what
// is sent in order arrives once and in order over a network that loses,
// repeats and shuffles, that what is sent loose arrives at most once, that
// ends that should not be let in are not, and that an end that goes is
// noticed. Over a network made up here, and once over real sockets on this
// machine.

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
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using check::expect;

// A network made up of nothing: what one end sends another gets some ticks
// later, or twice, or never, as chance has it.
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
        // A bit changed on the way, in every so many of the packets.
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

    // Of a thousand datagrams, how many are lost and how many come twice;
    // and how many ticks each takes, and up to how many more.
    std::uint64_t loss = 0;
    std::uint64_t twice = 0;
    std::uint64_t delay = 1;
    std::uint64_t jitter = 0;
    std::uint64_t now = 0;
    // The same chances every time it is run.
    chance::Stream chance{11};
    std::map<net::Address, std::deque<Crossing>> crossing;
    // Addresses that are another machine's too: what is sent to one goes
    // to the other.
    std::map<net::Address, net::Address> also;
    // Every so many packets, one has a bit changed: none, if nought. And
    // how many packets there have been, and how many were changed.
    std::uint64_t spoil = 0;
    std::uint64_t packets = 0;
    std::uint64_t spoiled = 0;
};

// One end's place on the made-up network.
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

// An end's own keys, made from a number: the same every time.
net::KeyPair own(std::uint8_t number) {
    net::Key secret{};
    secret.fill(number);
    return net::make_key_pair(secret);
}
constexpr std::uint64_t kBuild = 0xB111D;

// A message that says which it is, of a length that goes with it.
std::string message(int number, std::size_t length) {
    std::string made = std::to_string(number) + ":";
    chance::Stream filler(static_cast<std::uint64_t>(number));
    while (made.size() < length) {
        made.push_back(static_cast<char>(filler.get_next() & 0xFFU));
    }
    return made;
}

// Two ends find each other and send both ways, in order and loose, over a
// network that loses a fifth, repeats a tenth and shuffles.
void checks_sending() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, own(1));
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt,
                       kBuild, 2, own(2));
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
           "a client says hello and the server makes it a connection");
    if (came.size() != 1 || client.get_connection() == nullptr) {
        return;
    }
    net::Connection& up = *client.get_connection();
    net::Connection& down = *server.find_connection(came.front());

    wires.loss = 200;
    wires.twice = 100;
    wires.jitter = 5;
    // In order: two hundred of all lengths one way, one of them a fifth of
    // a megabyte, and fifty the other; and one loose each tick.
    std::vector<std::string> sent_up;
    std::vector<std::string> sent_down;
    for (int number = 0; number < 200; ++number) {
        const std::size_t length = number == 77 ? 200'000 : static_cast<std::size_t>(number) * 17;
        sent_up.push_back(message(number, length));
        up.send(sent_up.back());
    }
    for (int number = 0; number < 50; ++number) {
        sent_down.push_back(message(1000 + number, static_cast<std::size_t>(number) * 40));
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
            up.send_loose(message(5000 + ticks, 100));
            loose_sent += 1;
        }
        tick();
        std::ranges::move(down.take_messages(), std::back_inserter(got_up));
        std::ranges::move(up.take_messages(), std::back_inserter(got_down));
        for (const std::string& loose : down.take_loose_messages()) {
            loose_got[loose] += 1;
        }
    }
    expect(got_up == sent_up && got_down == sent_down,
           "what is sent in order arrives once, whole and in order, though a fifth is lost");
    expect(up.get_stats().pieces_resent > 50 && up.is_all_confirmed() && down.is_all_confirmed(),
           "by sending again what was lost, until all of it is said to have arrived");
    const bool once = std::ranges::all_of(loose_got, [](const auto& each) {
        return each.second == 1 && each.first == message(std::stoi(each.first), 100);
    });
    expect(once && loose_got.size() > 200 &&
               loose_got.size() < static_cast<std::size_t>(loose_sent),
           "what is sent loose arrives whole and once, or not at all");
    up.send_loose(std::string(5000, 'x'));
    expect(up.get_stats().messages_dropped == 1,
           "and what is too long for a packet is not sent loose");
    // A great many at once: the newest go, and the rest are let go.
    for (int number = 0; number < 1000; ++number) {
        up.send_loose(message(9000 + number, 100));
    }
    wires.loss = 0;
    wires.twice = 0;
    std::vector<std::string> flood;
    for (int ticks = 0; ticks < 30; ++ticks) {
        tick();
        std::ranges::move(down.take_loose_messages(), std::back_inserter(flood));
    }
    expect(up.get_stats().messages_dropped > 900 && flood.size() <= 80 &&
               std::ranges::find(flood, message(9999, 100)) != flood.end() &&
               std::ranges::find(flood, message(9000, 100)) == flood.end(),
           "of more loose messages than a few packets hold, the newest go and the oldest do not");
}

// Who is not let in, and what does not disturb a server.
void checks_refusing() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, own(1), 1);
    net::Client other_build(std::make_unique<End>(wires, net::Address{.ip = 3, .port = 9}),
                            kServerAt, kBuild + 1, 3, own(3));
    net::Client first(std::make_unique<End>(wires, net::Address{.ip = 4, .port = 9}), kServerAt,
                      kBuild, 4, own(4));
    net::Client second(std::make_unique<End>(wires, net::Address{.ip = 5, .port = 9}), kServerAt,
                       kBuild, 5, own(5));
    // Things that are not ours, from somewhere else: nothing, rubbish, and
    // a packet of a connection there is not.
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
           "a server with all the clients it takes refuses the next");
    if (first.get_connection() == nullptr) {
        return;
    }
    // A packet of the first's connection from somewhere else is not its.
    const std::uint64_t id = first.get_connection()->get_id();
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
           "a packet of a connection from somewhere else is not taken for the client's");
}

// A packet of a connection that is not sealed, as its bytes: its number
// and its frames; and a frame that is a piece of the stream.
std::string packet_of(std::uint64_t id, std::uint64_t number, std::string_view frames) {
    net::Writer head;
    head.write_u8(static_cast<std::uint8_t>(net::DatagramType::Packet));
    head.write_u64(id);
    head.write_u64(number);
    return head.take() + std::string(frames) + std::string(16, '\0');
}

std::string piece_of(std::uint64_t from, std::string_view bytes) {
    net::Writer frame;
    frame.write_u8(2);
    frame.write_u64(from);
    frame.write_u16(static_cast<std::uint16_t>(bytes.size()));
    frame.write_bytes(bytes);
    return frame.take();
}

// Whether a packet that is not sealed carries the start of the stream.
bool carries_start(std::string_view packet) {
    net::Reader frames(packet.substr(17, packet.size() - 17 - 16));
    while (frames.count_remaining() > 0 && frames.is_valid()) {
        const std::uint8_t frame = frames.read_u8();
        if (frame == 1) {
            static_cast<void>(frames.read_bytes(16));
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

// What comes of the stream ahead of what goes before it is kept within
// bounds, whatever the other end sends; and a piece that is not kept is
// not said to have come, so the stream never stops for want of it.
void checks_stream_kept() {
    constexpr std::uint64_t kId = 7;
    // Pieces of nothing, pieces far ahead, and more small ones than are
    // kept: nothing grows without end.
    net::Connection flooded(kId);
    std::uint64_t number = 0;
    for (std::uint64_t each = 0; each < 20000; ++each) {
        flooded.receive(packet_of(kId, ++number, piece_of(1'000'000 + (each * 70'000), "")), 1);
        flooded.receive(packet_of(kId, ++number, piece_of((1ULL << 40U) + each, "x")), 1);
    }
    const std::uint64_t far = flooded.get_stats().pieces_refused;
    for (std::uint64_t each = 0; each < 20000; ++each) {
        flooded.receive(packet_of(kId, ++number, piece_of(2 + (each * 2), "x")), 1);
    }
    expect(far == 20000 && flooded.count_early_pieces() == 8192 &&
               flooded.get_stats().pieces_refused == 20000 + (20000 - 8192),
           "pieces of nothing, pieces far ahead and too many small ones are not kept");
    // The longer of two pieces from the same place is the one kept: a
    // message of fourteen bytes, whose end comes first, short and then
    // whole.
    net::Connection pieced(kId);
    net::Writer stream;
    stream.write_u32(14);
    stream.write_bytes("fourteen bytes");
    const std::string bytes = stream.take();
    pieced.receive(packet_of(kId, 1, piece_of(10, std::string_view(bytes).substr(10, 2))), 1);
    pieced.receive(packet_of(kId, 2, piece_of(10, std::string_view(bytes).substr(10))), 1);
    pieced.receive(packet_of(kId, 3, piece_of(0, std::string_view(bytes).substr(0, 10))), 1);
    const std::vector<std::string> whole = pieced.take_messages();
    expect(whole.size() == 1 && whole.front() == "fourteen bytes" &&
               pieced.count_early_pieces() == 0,
           "of two pieces from the same place, the longer is kept");
    // More sent than is kept ahead, with the start of it lost for a long
    // while: what was not kept was not said to have come, and is sent
    // again until it is.
    net::Connection from(kId);
    net::Connection to(kId);
    const std::string much(std::size_t{5} << 20U, 'm');
    from.send(much);
    std::vector<std::string> came;
    std::uint64_t now = 0;
    for (; now < 6000 && came.empty(); ++now) {
        for (const std::string& packet : from.make_packets(now)) {
            if (now >= 400 || !carries_start(packet)) {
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
           "a stream with more ahead than is kept goes on once what was missing comes");
}

// Forty ticks of the same message sent both ways it can be, between two
// ends that pack what they carry or two that do not: whether every one
// arrived as it was sent, and how many bytes it took.
std::pair<bool, std::uint64_t> carried(const std::string& message, const std::string& dictionary,
                                       bool packs) {
    constexpr std::uint64_t kId = 9;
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
        std::ranges::move(to.take_messages(), std::back_inserter(came));
        std::ranges::move(to.take_loose_messages(), std::back_inserter(came));
    }
    const bool all = came.size() == 80 && std::ranges::all_of(came, [&](const std::string& each) {
                         return each == message;
                     });
    return {all, from.get_stats().bytes_sent};
}

// What packets carry goes packed with a dictionary both ends have, and
// comes out as it went in; what does not get shorter goes as it is; and
// what says it is packed and is not, or would unpack to more than a packet
// holds, is refused.
void checks_packing() {
    const std::string dictionary = "a message of the usual kind, with its usual names: ";
    net::Compressor packer(dictionary);
    const std::string usual = "a message of the usual kind, with its usual names: 42";
    const std::optional<std::string> packed = packer.compress(usual);
    // Bytes that are like nothing: each from the one before.
    std::string noise(200, '\0');
    std::uint64_t state = 11;
    for (char& each : noise) {
        state = (state * 6364136223846793005ULL) + 1442695040888963407ULL;
        each = static_cast<char>(state >> 56U);
    }
    expect(packed && packed->size() < usual.size() / 2 &&
               packer.decompress(*packed, 100) == usual && !packer.compress(noise) &&
               !packer.decompress(noise, 4096),
           "what is like the dictionary packs to less than half and unpacks the same; what is "
           "like nothing does not pack, and what is not packed does not unpack");
    const std::optional<std::string> much = packer.compress(std::string(100'000, 'z'));
    expect(much && much->size() < 100 && !packer.decompress(*much, 1200) &&
               packer.decompress(*much, 100'000).has_value(),
           "what would unpack to more than it may is refused");
    const auto [plain_came, plain_bytes] = carried(usual, dictionary, false);
    const auto [packed_came, packed_bytes] = carried(usual, dictionary, true);
    expect(plain_came && packed_came && packed_bytes * 2 < plain_bytes,
           "two ends that pack carry the same messages in under half the bytes");
    // One that does not pack takes nothing that says it is packed.
    net::Connection packs(7);
    packs.set_compressor(std::make_shared<net::Compressor>(dictionary));
    net::Connection plain(7);
    packs.send(usual);
    bool taken = false;
    for (const std::string& packet : packs.make_packets(1)) {
        taken = plain.receive(packet, 1) || taken;
    }
    expect(!taken && plain.take_messages().empty(),
           "an end with nothing to unpack with does not take a packed packet");
}

// An end that stops is noticed by the other, after ten seconds.
void checks_going() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, own(1));
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt,
                       kBuild, 2, own(2));
    net::Client nobody(std::make_unique<End>(wires, net::Address{.ip = 7, .port = 9}),
                       net::Address{.ip = 99, .port = 1}, kBuild, 7, own(7));
    for (int ticks = 0; ticks < 300; ++ticks) {
        wires.now += 1;
        client.run_tick();
        nobody.run_tick();
        server.run_tick();
    }
    const std::vector<std::uint64_t> came = server.take_connected();
    expect(came.size() == 1 && client.get_connection() != nullptr && !client.is_gone() &&
               server.take_disconnected().empty() && !nobody.is_gone(),
           "two ends with nothing to say stay with each other");
    // The client stops; then the server does.
    std::size_t went = 0;
    for (int ticks = 0; ticks < 700; ++ticks) {
        wires.now += 1;
        nobody.run_tick();
        server.run_tick();
        went += server.take_disconnected().size();
    }
    expect(went == 1 && !came.empty() && server.find_connection(came.front()) == nullptr,
           "a server stops waiting for a client that has not been heard from for ten seconds");
    expect(nobody.is_gone() && nobody.get_connection() == nullptr,
           "and a client for a server that never answers");
}

// What a hello with someone else's address gets, and what a goodbye does.
void checks_showing() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, own(1));
    // A hello as a client's is, sent as if from somewhere that never
    // hears the answer.
    const net::Address forged{.ip = 50, .port = 9};
    std::string hello;
    hello.push_back(static_cast<char>(net::DatagramType::Hello));
    hello.append({static_cast<char>(net::kProtocol), 0, 0, 0});
    for (int part = 0; part < 8; ++part) {
        hello.push_back(static_cast<char>((kBuild >> (8U * static_cast<unsigned>(part))) & 0xFFU));
    }
    hello.append(8, '\x07');
    hello.append(32, '\x09');
    hello.resize(160, '\0');
    wires.send(forged, kServerAt, hello);
    for (int ticks = 0; ticks < 400; ++ticks) {
        wires.now += 1;
        server.run_tick();
    }
    expect(server.take_connected().empty() && wires.crossing[forged].size() == 1 &&
               wires.crossing[forged].front().bytes.size() <= hello.size(),
           "a hello from somewhere that never answers gets one answer, no longer than it, and "
           "no connection");

    auto client = std::make_unique<net::Client>(
        std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt, kBuild, 2,
        own(2));
    std::vector<std::uint64_t> came;
    for (int ticks = 0; ticks < 10; ++ticks) {
        wires.now += 1;
        client->run_tick();
        server.run_tick();
        std::ranges::move(server.take_connected(), std::back_inserter(came));
    }
    // The client is done with, and says so.
    client.reset();
    std::vector<std::uint64_t> went;
    for (int ticks = 0; ticks < 5; ++ticks) {
        wires.now += 1;
        server.run_tick();
        std::ranges::move(server.take_disconnected(), std::back_inserter(went));
    }
    expect(came.size() == 1 && went == came && server.find_connection(came.front()) == nullptr,
           "a client that says goodbye is gone at once, not ten seconds on");
}

// Each end knows the other by its key; a server with another key than the
// one expected is a stranger; and a packet changed on the way is no packet.
void checks_sealed() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, own(1));
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt,
                       kBuild, 2, own(2), own(1).public_key);
    net::Client wary(std::make_unique<End>(wires, net::Address{.ip = 3, .port = 9}), kServerAt,
                     kBuild, 3, own(3), own(9).public_key);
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
    expect(client.get_connection() != nullptr && server.find_key(id) == own(2).public_key &&
               client.get_host_key() == own(1).public_key,
           "each end knows the other by the key it keeps");
    expect(wary.get_refusal() == net::Refusal::WrongKey && wary.get_connection() == nullptr,
           "a client told to expect another key has nothing to do with the server");
    if (client.get_connection() == nullptr || server.find_connection(id) == nullptr) {
        return;
    }
    // Every other packet has a bit changed on the way; and one that got
    // through is sent a second time by someone listening.
    wires.spoil = 2;
    std::vector<std::string> sent;
    std::vector<std::string> got;
    for (int number = 0; number < 30; ++number) {
        sent.push_back(message(number, 2000));
        client.get_connection()->send(sent.back());
    }
    for (int ticks = 0; ticks < 600 && got.size() < sent.size(); ++ticks) {
        wires.now += 1;
        client.run_tick();
        server.run_tick();
        std::ranges::move(server.find_connection(id)->take_messages(), std::back_inserter(got));
    }
    expect(got == sent && wires.spoiled > 20 && !server.find_connection(id)->is_broken(),
           "a packet changed on the way is not taken, and what it carried goes again");
}

// A network whose answers take longer than was first waited for, and a
// host that answers from another address than it was asked at.
void checks_slow_and_elsewhere() {
    Wires wires;
    wires.delay = 40;
    const net::Address asked_at{.ip = 77, .port = 7000};
    wires.also[asked_at] = kServerAt;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, own(1));
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), asked_at,
                       kBuild, 2, own(2));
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
                sent.push_back(message(number, 3000));
                connection->send(sent.back());
            }
        }
        if (net::Connection* connection = server.find_connection(id)) {
            std::ranges::move(connection->take_messages(), std::back_inserter(got));
        }
        if (ticks > 200 && client.get_connection() == nullptr) {
            break;
        }
    }
    expect(client.get_connection() != nullptr && got == sent && !sent.empty(),
           "a host that answers from another address than it was asked at is still found");
    expect(client.get_connection() != nullptr && client.get_connection()->is_all_confirmed() &&
               client.get_connection()->get_stats().pieces_resent < 400 && wires.now < 2000,
           "answers that take longer than was waited for still count, and the wait grows to fit");
}

// One of the published examples of the exchange, from the cacophony
// library's file of them (github.com/haskell-cryptography/cacophony,
// vectors/cacophony.txt), in letters: what both ends know beforehand, each
// end's own secret and the one it makes for the once, what each of the
// first five messages carries and what it is as sent, and what the
// exchange's hash comes to.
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

// Bytes from letters, two letters a byte.
std::string bytes_of(std::string_view letters) {
    std::string bytes;
    for (std::size_t at = 0; at + 1 < letters.size(); at += 2) {
        bytes.push_back(
            static_cast<char>(std::stoi(std::string(letters.substr(at, 2)), nullptr, 16)));
    }
    return bytes;
}

net::Key key_from(std::string_view letters) {
    return net::parse_key(letters).value_or(net::Key{});
}

// The exchange of keys comes out as the published example of it does, byte
// for byte, and nothing but the right bytes opens what is sealed.
void checks_keys() {
    net::Handshake beginner(true, net::make_key_pair(key_from(kBeginnerOwn)),
                            key_from(kBeginnerPassing), bytes_of(kBefore));
    net::Handshake answerer(false, net::make_key_pair(key_from(kAnswererOwn)),
                            key_from(kAnswererPassing), bytes_of(kBefore));
    bool same = true;
    for (std::size_t step = 0; step < 3; ++step) {
        net::Handshake& writes = step % 2 == 0 ? beginner : answerer;
        net::Handshake& reads = step % 2 == 0 ? answerer : beginner;
        const std::string message = writes.write(bytes_of(kCarried.at(step)));
        same = same && message == bytes_of(kSent.at(step)) &&
               reads.read(message) == bytes_of(kCarried.at(step));
    }
    const net::Handshake::Keys begun = beginner.make_keys();
    const net::Handshake::Keys answered = answerer.make_keys();
    expect(same && beginner.is_done() && answerer.is_done() &&
               std::string(beginner.get_hash().begin(), beginner.get_hash().end()) ==
                   bytes_of(kExchangeHash) &&
               beginner.get_hash() == answerer.get_hash(),
           "the three messages that agree keys are those of the published example, byte for byte");
    expect(beginner.get_their_key() == net::make_key_pair(key_from(kAnswererOwn)).public_key &&
               answerer.get_their_key() == net::make_key_pair(key_from(kBeginnerOwn)).public_key &&
               begun.sending == answered.receiving && begun.receiving == answered.sending,
           "each end has the other's own key, and the two keys to seal with");
    // The example's next two messages, the answerer's and then the
    // beginner's, each the first sealed with its key.
    expect(net::seal(answered.sending, 0, {}, bytes_of(kCarried.at(3))) == bytes_of(kSent.at(3)) &&
               net::seal(begun.sending, 0, {}, bytes_of(kCarried.at(4))) == bytes_of(kSent.at(4)),
           "and what is sealed with them is what the example has");
    const std::string sealed = net::seal(begun.sending, 7, "beside", "some bytes");
    std::string changed = sealed;
    changed[3] = changed[3] == 'x' ? 'y' : 'x';
    expect(net::unseal(answered.receiving, 7, "beside", sealed) == "some bytes" &&
               !net::unseal(answered.receiving, 8, "beside", sealed) &&
               !net::unseal(answered.receiving, 7, "other", sealed) &&
               !net::unseal(answered.sending, 7, "beside", sealed) &&
               !net::unseal(answered.receiving, 7, "beside", changed),
           "what is sealed opens only with its key, its number and what went beside it, whole");
    // Someone who is neither end: their second message is not taken.
    net::Handshake again(true, net::make_key_pair(key_from(kBeginnerOwn)),
                         key_from(kBeginnerPassing), bytes_of(kBefore));
    net::Handshake other(false, net::make_key_pair(key_from(kAnswererOwn)),
                         key_from(kAnswererPassing), "something else beforehand");
    const std::optional<std::string> first = other.read(again.write());
    expect(first.has_value() && !again.read(other.write()) && !again.is_done(),
           "two ends that do not agree on what went before come to nothing");
    const net::Key made = net::generate_random_key();
    expect(net::parse_key(net::format_key(made)) == made && !net::parse_key("not a key") &&
               net::generate_random_key() != made,
           "a key is written out and read back, and no two made are the same");
}

// The same over real sockets, on this machine.
void checks_sockets() {
    std::string why;
    const net::Address here{.ip = net::kLocalhost, .port = 0};
    std::unique_ptr<net::Udp> listening = net::open_udp(here, &why);
    std::unique_ptr<net::Udp> calling = net::open_udp(here, &why);
    expect(listening && calling, "sockets are opened on this machine");
    if (!listening || !calling) {
        std::printf("  %s\n", why.c_str());
        return;
    }
    const std::optional<net::Address> at = net::find_address("127.0.0.1", listening->get_port());
    expect(at && at->ip == net::kLocalhost && at->port == listening->get_port(),
           "an address as written is where the machine is");
    if (!at) {
        return;
    }
    net::Server server(std::move(listening), kBuild, 1, own(1));
    net::Client client(std::move(calling), *at, kBuild, 2, own(2));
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
                connection->send(message(number, static_cast<std::size_t>(number) * 300));
            }
        }
        if (net::Connection* connection = server.find_connection(id)) {
            std::ranges::move(connection->take_messages(), std::back_inserter(got));
        }
    }
    bool same = got.size() == 20;
    for (std::size_t number = 0; same && number < got.size(); ++number) {
        same = got[number] == message(static_cast<int>(number), number * 300);
    }
    expect(same, "two ends find each other over real sockets and send in order");
}

} // namespace

int main() {
    return check::guarded([] {
        checks_sending();
        checks_refusing();
        checks_stream_kept();
        checks_packing();
        checks_going();
        checks_showing();
        checks_sealed();
        checks_slow_and_elsewhere();
        checks_keys();
        checks_sockets();
        return check::summary("ersatsz-netcheck");
    });
}
