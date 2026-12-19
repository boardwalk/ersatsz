// Checks the transport (src/net): that two ends find each other, that what
// is sent in order arrives once and in order over a network that loses,
// repeats and shuffles, that what is sent loose arrives at most once, that
// ends that should not be let in are not, and that an end that goes is
// noticed. Over a network made up here, and once over real sockets on this
// machine.

#include "net/connection.h"
#include "net/datagrams.h"
#include "net/peer.h"
#include "net/udp.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {

int checks = 0;
int failures = 0;

void expect(bool ok, const char* what) {
    checks += 1;
    if (!ok) {
        failures += 1;
        std::printf("FAILED: %s\n", what);
    }
}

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
        if (chance() % kParts < loss) {
            return;
        }
        const int times = chance() % kParts < twice ? 2 : 1;
        for (int time = 0; time < times; ++time) {
            const std::uint64_t more = jitter > 0 ? chance() % (jitter + 1) : 0;
            crossing[to].push_back(
                {.due = now + delay + more, .from = from, .bytes = std::string(bytes)});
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
    // NOLINTNEXTLINE(bugprone-random-generator-seed)
    std::mt19937_64 chance{11};
    std::map<net::Address, std::deque<Crossing>> crossing;
    // Addresses that are another machine's too: what is sent to one goes
    // to the other.
    std::map<net::Address, net::Address> also;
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
constexpr std::uint64_t kBuild = 0xB111D;

// A message that says which it is, of a length that goes with it.
std::string message(int number, std::size_t length) {
    std::string made = std::to_string(number) + ":";
    std::mt19937 filler(static_cast<unsigned>(number));
    while (made.size() < length) {
        made.push_back(static_cast<char>(filler() & 0xFFU));
    }
    return made;
}

// Two ends find each other and send both ways, in order and loose, over a
// network that loses a fifth, repeats a tenth and shuffles.
void checks_sending() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1);
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt,
                       kBuild, 2);
    const auto tick = [&] {
        wires.now += 1;
        client.tick();
        server.tick();
    };
    for (int ticks = 0; ticks < 10; ++ticks) {
        tick();
    }
    const std::vector<std::uint64_t> came = server.came();
    expect(came.size() == 1 && client.connection() != nullptr &&
               server.connection(came.empty() ? 0 : came.front()) != nullptr &&
               client.connection()->id() == came.front(),
           "a client says hello and the server makes it a connection");
    if (came.size() != 1 || client.connection() == nullptr) {
        return;
    }
    net::Connection& up = *client.connection();
    net::Connection& down = *server.connection(came.front());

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
        std::ranges::move(down.received(), std::back_inserter(got_up));
        std::ranges::move(up.received(), std::back_inserter(got_down));
        for (const std::string& loose : down.received_loose()) {
            loose_got[loose] += 1;
        }
    }
    expect(got_up == sent_up && got_down == sent_down,
           "what is sent in order arrives once, whole and in order, though a fifth is lost");
    expect(up.stats().sent_again > 50 && up.all_arrived() && down.all_arrived(),
           "by sending again what was lost, until all of it is said to have arrived");
    const bool once = std::ranges::all_of(loose_got, [](const auto& each) {
        return each.second == 1 && each.first == message(std::stoi(each.first), 100);
    });
    expect(once && loose_got.size() > 200 &&
               loose_got.size() < static_cast<std::size_t>(loose_sent),
           "what is sent loose arrives whole and once, or not at all");
    up.send_loose(std::string(5000, 'x'));
    expect(up.stats().dropped == 1, "and what is too long for a packet is not sent loose");
    // A great many at once: the newest go, and the rest are let go.
    for (int number = 0; number < 1000; ++number) {
        up.send_loose(message(9000 + number, 100));
    }
    wires.loss = 0;
    wires.twice = 0;
    std::vector<std::string> flood;
    for (int ticks = 0; ticks < 30; ++ticks) {
        tick();
        std::ranges::move(down.received_loose(), std::back_inserter(flood));
    }
    expect(up.stats().dropped > 900 && flood.size() <= 80 &&
               std::ranges::find(flood, message(9999, 100)) != flood.end() &&
               std::ranges::find(flood, message(9000, 100)) == flood.end(),
           "of more loose messages than a few packets hold, the newest go and the oldest do not");
}

// Who is not let in, and what does not disturb a server.
void checks_refusing() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1, 1);
    net::Client other_build(std::make_unique<End>(wires, net::Address{.ip = 3, .port = 9}),
                            kServerAt, kBuild + 1, 3);
    net::Client first(std::make_unique<End>(wires, net::Address{.ip = 4, .port = 9}), kServerAt,
                      kBuild, 4);
    net::Client second(std::make_unique<End>(wires, net::Address{.ip = 5, .port = 9}), kServerAt,
                       kBuild, 5);
    // Things that are not ours, from somewhere else: nothing, rubbish, and
    // a packet of a connection there is not.
    End stranger(wires, net::Address{.ip = 6, .port = 9});
    stranger.send(kServerAt, "");
    stranger.send(kServerAt, std::string(300, '\x01'));
    stranger.send(kServerAt, std::string(40, '\x04'));
    for (int ticks = 0; ticks < 10; ++ticks) {
        wires.now += 1;
        other_build.tick();
        first.tick();
        server.tick();
    }
    for (int ticks = 0; ticks < 40; ++ticks) {
        wires.now += 1;
        second.tick();
        first.tick();
        server.tick();
    }
    expect(other_build.refused() == net::Refusal::Build && other_build.connection() == nullptr,
           "a client of another build is refused, and told why");
    expect(first.connection() != nullptr && second.refused() == net::Refusal::Full &&
               server.came().size() == 1,
           "a server with all the clients it takes refuses the next");
    if (first.connection() == nullptr) {
        return;
    }
    // A packet of the first's connection from somewhere else is not its.
    const std::uint64_t id = first.connection()->id();
    net::Connection thief(id);
    thief.send("not from the client");
    for (const std::string& packet : thief.packets(1)) {
        stranger.send(kServerAt, packet);
    }
    for (int ticks = 0; ticks < 10; ++ticks) {
        wires.now += 1;
        first.tick();
        server.tick();
    }
    expect(server.connection(id) != nullptr && server.connection(id)->received().empty(),
           "a packet of a connection from somewhere else is not taken for the client's");
}

// An end that stops is noticed by the other, after ten seconds.
void checks_going() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1);
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt,
                       kBuild, 2);
    net::Client nobody(std::make_unique<End>(wires, net::Address{.ip = 7, .port = 9}),
                       net::Address{.ip = 99, .port = 1}, kBuild, 7);
    for (int ticks = 0; ticks < 300; ++ticks) {
        wires.now += 1;
        client.tick();
        nobody.tick();
        server.tick();
    }
    const std::vector<std::uint64_t> came = server.came();
    expect(came.size() == 1 && client.connection() != nullptr && !client.gone() &&
               server.went().empty() && !nobody.gone(),
           "two ends with nothing to say stay with each other");
    // The client stops; then the server does.
    std::size_t went = 0;
    for (int ticks = 0; ticks < 700; ++ticks) {
        wires.now += 1;
        nobody.tick();
        server.tick();
        went += server.went().size();
    }
    expect(went == 1 && !came.empty() && server.connection(came.front()) == nullptr,
           "a server stops waiting for a client that has not been heard from for ten seconds");
    expect(nobody.gone() && nobody.connection() == nullptr,
           "and a client for a server that never answers");
}

// What a hello with someone else's address gets, and what a goodbye does.
void checks_showing() {
    Wires wires;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1);
    // A hello as a client's is, sent as if from somewhere that never
    // hears the answer.
    const net::Address forged{.ip = 50, .port = 9};
    std::string hello;
    hello.push_back(static_cast<char>(net::Kind::Hello));
    hello.append({static_cast<char>(net::kProtocol), 0, 0, 0});
    for (int part = 0; part < 8; ++part) {
        hello.push_back(static_cast<char>((kBuild >> (8U * static_cast<unsigned>(part))) & 0xFFU));
    }
    hello.append(8, '\x07');
    hello.resize(64, '\0');
    wires.send(forged, kServerAt, hello);
    for (int ticks = 0; ticks < 400; ++ticks) {
        wires.now += 1;
        server.tick();
    }
    expect(server.came().empty() && wires.crossing[forged].size() == 1,
           "a hello from somewhere that never answers gets one short answer and no connection");

    auto client = std::make_unique<net::Client>(
        std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), kServerAt, kBuild, 2);
    std::vector<std::uint64_t> came;
    for (int ticks = 0; ticks < 10; ++ticks) {
        wires.now += 1;
        client->tick();
        server.tick();
        std::ranges::move(server.came(), std::back_inserter(came));
    }
    // The client is done with, and says so.
    client.reset();
    std::vector<std::uint64_t> went;
    for (int ticks = 0; ticks < 5; ++ticks) {
        wires.now += 1;
        server.tick();
        std::ranges::move(server.went(), std::back_inserter(went));
    }
    expect(came.size() == 1 && went == came && server.connection(came.front()) == nullptr,
           "a client that says goodbye is gone at once, not ten seconds on");
}

// A network whose answers take longer than was first waited for, and a
// host that answers from another address than it was asked at.
void checks_slow_and_elsewhere() {
    Wires wires;
    wires.delay = 40;
    const net::Address asked_at{.ip = 77, .port = 7000};
    wires.also[asked_at] = kServerAt;
    net::Server server(std::make_unique<End>(wires, kServerAt), kBuild, 1);
    net::Client client(std::make_unique<End>(wires, net::Address{.ip = 2, .port = 9}), asked_at,
                       kBuild, 2);
    std::vector<std::string> sent;
    std::vector<std::string> got;
    std::uint64_t id = 0;
    for (int ticks = 0; ticks < 3000 && (got.size() < 20 || !client.connection()->all_arrived());
         ++ticks) {
        wires.now += 1;
        client.tick();
        server.tick();
        for (const std::uint64_t each : server.came()) {
            id = each;
        }
        if (net::Connection* connection = client.connection();
            connection != nullptr && sent.empty()) {
            for (int number = 0; number < 20; ++number) {
                sent.push_back(message(number, 3000));
                connection->send(sent.back());
            }
        }
        if (net::Connection* connection = server.connection(id)) {
            std::ranges::move(connection->received(), std::back_inserter(got));
        }
        if (ticks > 200 && client.connection() == nullptr) {
            break;
        }
    }
    expect(client.connection() != nullptr && got == sent && !sent.empty(),
           "a host that answers from another address than it was asked at is still found");
    expect(client.connection() != nullptr && client.connection()->all_arrived() &&
               client.connection()->stats().sent_again < 400 && wires.now < 2000,
           "answers that take longer than was waited for still count, and the wait grows to fit");
}

// The same over real sockets, on this machine.
void checks_sockets() {
    std::string why;
    const net::Address here{.ip = net::kThisMachine, .port = 0};
    std::unique_ptr<net::Udp> listening = net::open_udp(here, &why);
    std::unique_ptr<net::Udp> calling = net::open_udp(here, &why);
    expect(listening && calling, "sockets are opened on this machine");
    if (!listening || !calling) {
        std::printf("  %s\n", why.c_str());
        return;
    }
    const std::optional<net::Address> at = net::address_of("127.0.0.1", listening->port());
    expect(at && at->ip == net::kThisMachine && at->port == listening->port(),
           "an address as written is where the machine is");
    if (!at) {
        return;
    }
    net::Server server(std::move(listening), kBuild, 1);
    net::Client client(std::move(calling), *at, kBuild, 2);
    std::vector<std::string> got;
    std::uint64_t id = 0;
    bool sent = false;
    for (int ticks = 0; ticks < 2000 && got.size() < 20; ++ticks) {
        client.tick();
        server.tick();
        for (const std::uint64_t each : server.came()) {
            id = each;
        }
        if (net::Connection* connection = client.connection(); connection != nullptr && !sent) {
            sent = true;
            for (int number = 0; number < 20; ++number) {
                connection->send(message(number, static_cast<std::size_t>(number) * 300));
            }
        }
        if (net::Connection* connection = server.connection(id)) {
            std::ranges::move(connection->received(), std::back_inserter(got));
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
    try {
        checks_sending();
        checks_refusing();
        checks_going();
        checks_showing();
        checks_slow_and_elsewhere();
        checks_sockets();
    } catch (const std::exception& error) {
        std::printf("FAILED: %s\n", error.what());
        return 1;
    }
    std::printf("ersatsz-netcheck: %d of %d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
