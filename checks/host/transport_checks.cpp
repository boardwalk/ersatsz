#include "transport_checks.h"
#include "common/scripts.h"
#include "common/wires.h"

#include "far.h"

#include "common/check.h"
#include "game/host.h"
#include "game/level.h"
#include "game/messages.h"
#include "net/noise.h"
#include "session/predictor.h"
#include "session/server.h"
#include "session/transport.h"
#include "sim/input.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace hostcheck {

using check::End;
using check::expect;
using check::Wires;

namespace {

// A client on another machine. Everything from the host comes over the
// transport.
struct Elsewhere {
    Elsewhere(Wires& wires, const net::Address& at, const net::Address& host)
        : joining(std::make_unique<End>(wires, at), host, "", at.ip,
                  net::make_key_pair(net::generate_random_key())),
          ahead(joining.get_link()) {}

    void run_tick(const std::map<session::Seat, sim::Input>& asked = {}) {
        joining.receive();
        for (const session::HostMessage& told : ahead.receive_messages()) {
            if (const auto* welcome = std::get_if<game::Welcome>(&told)) {
                welcomes.push_back(*welcome);
            }
        }
        ahead.run_tick(asked);
        joining.send();
    }

    session::ClientTransport joining;
    session::Predictor ahead;
    std::vector<game::Welcome> welcomes;
};

} // namespace

// With few packets a second, ticks wait for theirs, which must not count as lost.
void check_slow_sending() {
    const game::Recipe recipe = game::make_generated_dungeon_recipe("hall", 1);
    std::optional<world::Level> made = game::make_level(recipe, {}, check::get_scripts());
    if (!made) {
        expect(false, "a dungeon is generated, to send slowly from");
        return;
    }
    auto game = std::make_unique<game::Host>(std::move(*made), std::nullopt, check::get_scripts(),
                                             false, recipe, script::read_scripts);
    game->set_send_rate(10);
    session::Server host(std::move(game));
    Wires wires;
    const net::Address host_at{.ip = 1, .port = session::kPort};
    session::HostTransport hosting(host, std::make_unique<End>(wires, host_at), 9,
                                   net::make_key_pair(net::generate_random_key()));
    Elsewhere one(wires, {.ip = 2, .port = 5}, host_at);
    const auto run_ticks = [&](int count) {
        for (int tick = 0; tick < count; ++tick) {
            wires.now += 1;
            one.run_tick();
            hosting.receive();
            host.run_tick();
            hosting.send();
        }
    };
    run_ticks(200);
    const std::uint64_t before = one.ahead.get_stats().repeated_ticks;
    run_ticks(200);
    expect(one.ahead.get_stats().confirmed > timing::Tick{300} &&
               one.ahead.get_stats().repeated_ticks == before,
           "a host that sends ten times a second sends each tick once when nothing is lost");
}

namespace {

// A stranger can send any number of requests at once, but not make a tick long with them.
void check_many_requests(session::Server& host) {
    const std::shared_ptr<session::Link> link = host.connect();
    for (int number = 0; number < 100; ++number) {
        link->to_host.emplace_back(game::ListCharacters{.seat = {1}});
        link->to_host.emplace_back(session::FollowProgress{});
    }
    host.receive_messages();
    expect(link->to_host.size() == 98 &&
               std::ranges::all_of(link->to_host,
                                   [](const auto& each) {
                                       return std::holds_alternative<game::ListCharacters>(each);
                                   }),
           "a host handles a few of a stranger's requests in a tick, and the rest later");
    host.disconnect(*link);
}

} // namespace

void check_transport() {
    const game::Recipe recipe = game::make_generated_dungeon_recipe("hall", 1);
    std::optional<world::Level> made = game::make_level(recipe, {}, check::get_scripts());
    if (!made) {
        expect(false, "a dungeon is generated, for clients on other machines");
        return;
    }
    session::Server host(
        game::create_host(std::move(*made), std::nullopt, check::get_scripts(), false, recipe));
    Wires wires;
    const net::Address host_at{.ip = 1, .port = session::kPort};
    session::HostTransport hosting(host, std::make_unique<End>(wires, host_at), 9,
                                   net::make_key_pair(net::generate_random_key()));
    Elsewhere one(wires, {.ip = 2, .port = 5}, host_at);
    Elsewhere two(wires, {.ip = 3, .port = 5}, host_at);
    bool two_there = true;
    const auto turn = [&](const sim::Input& first, const sim::Input& second) {
        wires.now += 1;
        one.run_tick({{{1}, first}});
        if (two_there) {
            two.run_tick({{{1}, second}});
        }
        hosting.receive();
        host.run_tick();
        hosting.send();
    };
    wires.loss = 100;
    wires.jitter = 2;
    one.joining.get_link()->to_host.emplace_back(
        game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    two.joining.get_link()->to_host.emplace_back(
        game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 500; ++tick) {
        turn(walk_square(tick, 25), walk_square(tick + 40, 30));
    }
    const session::PredictionStats first = one.ahead.get_stats();
    const session::PredictionStats second = two.ahead.get_stats();
    expect(one.welcomes.size() == 1 && two.welcomes.size() == 1 && host.count_players() == 2 &&
               hosting.count_clients() == 2,
           "two clients connect to a host, and a player of each joins");
    expect(first.mismatches == 0 && second.mismatches == 0 && first.confirmed > timing::Tick{400} &&
               second.confirmed > timing::Tick{400} && first.repeated_ticks > 0 &&
               one.joining.count_unreadable() == 0 && two.joining.count_unreadable() == 0 &&
               one.ahead.get_simulation() != nullptr &&
               one.ahead.get_simulation()->get_characters().size() == 2,
           "each client has the other's character, and matches the host");
    for (int tick = 0; tick < 240; ++tick) {
        wires.now += 1;
        two.run_tick({{{1}, walk_square(tick, 30)}});
        hosting.receive();
        host.run_tick();
        hosting.send();
    }
    for (int tick = 0; tick < 120; ++tick) {
        turn(walk_square(tick, 25), walk_square(tick + 40, 30));
    }
    // Without losses, nothing is sent again.
    const std::uint64_t loss = std::exchange(wires.loss, 0);
    for (int tick = 0; tick < 60; ++tick) {
        turn(walk_square(tick, 25), walk_square(tick + 40, 30));
    }
    const std::uint64_t sent_before = wires.sent[host_at];
    for (int tick = 0; tick < 120; ++tick) {
        turn(walk_square(tick, 25), walk_square(tick + 40, 30));
    }
    expect(one.ahead.get_stats().mismatches == 0 &&
               host.get_simulation().get_tick() - one.ahead.get_stats().confirmed < 20,
           "a client that was silent for a few seconds catches up");
    // Two clients for two seconds, at the usual twenty times a second.
    const std::uint64_t sent = wires.sent[host_at] - sent_before;
    expect(sent >= 76 && sent <= 84,
           "the host sends each client packets at its send rate, not one for each tick");
    wires.loss = loss;
    // After ten seconds of silence, the client's players leave.
    two_there = false;
    for (int tick = 0; tick < 700; ++tick) {
        turn(walk_square(tick, 25), {});
    }
    expect(host.count_players() == 1 && hosting.count_clients() == 1 &&
               one.ahead.get_stats().mismatches == 0 &&
               one.ahead.get_simulation()->get_characters().size() == 1,
           "the players of a client that leaves are removed, and the other client sees it");
    check_many_requests(host);
    for (int number = 0; number < 2000; ++number) {
        one.joining.get_link()->to_host.emplace_back(game::ListCharacters{.seat = {1}});
    }
    for (int tick = 0; tick < 120 && hosting.count_clients() > 0; ++tick) {
        turn({}, {});
    }
    expect(hosting.count_clients() == 0 && host.count_players() == 0,
           "a client that sends requests much faster than they are handled is disconnected");
}

} // namespace hostcheck
