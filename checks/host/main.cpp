// Checks the host with several players: joining, seats, input, accounts,
// prediction, the transport, and a world that is saved and opened again. The
// world is made from the map MAP, made level: a small map from ersatsz-mapgen
// is enough. Usage: ersatsz-hostcheck MAP

#include "account/account.h"
#include "admin.h"
#include "assets/assets.h"
#include "chance/chance.h"
#include "command_checks.h"
#include "common/check.h"
#include "common/scripts.h"
#include "crash_checks.h"
#include "dungeon/generator.h"
#include "far.h"
#include "follower.h"
#include "forget_checks.h"
#include "game/host.h"
#include "game/level.h"
#include "heard.h"
#include "land/map.h"
#include "land/map_land.h"
#include "net/datagrams.h"
#include "physics/runtime.h"
#include "place_checks.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "script_checks.h"
#include "session/lag.h"
#include "session/link.h"
#include "session/predictor.h"
#include "session/replica.h"
#include "session/transport.h"
#include "session/wire.h"
#include "sim/encoding.h"
#include "sim/sim.h"
#include "store/store.h"
#include "tick_rate_checks.h"
#include "timing/timing.h"
#include "wires.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <print>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace {

using check::expect;
using hostcheck::Far;
using hostcheck::Follower;
using hostcheck::Heard;
using hostcheck::log_in;
using hostcheck::measure_distance;
using hostcheck::receive_all;
using hostcheck::request_characters;
using hostcheck::send_request;
using hostcheck::sort_messages;
using hostcheck::walk_square;

// A floor of 20 by 10 metres, with the start near its west end.
world::Level make_floor_level() {
    world::Level level;
    const world::Cell base(5000, 20, -3000);
    level.pieces.push_back(world::make_grid_piece(
        world::Shape::Box, {.low = base + world::Cell(0, -2, 0), .size = {40, 2, 20}},
        world::Surface::Stone, world::Side::East));
    level.start = world::make_position(base + world::Cell(4, 0, 10));
    return level;
}

// Puts a ball 1.5 m west of the start, and a gate far to the east.
void put_ball_and_gate(world::Level& level) {
    level.objects.push_back({
        .kind = "ball",
        .position = world::add_offset(level.start, {-1.5F, 0.0F, 0.0F}),
        .values = {},
    });
    level.objects.push_back({
        .kind = "gate",
        .position = world::make_position(world::get_cell(level.start) + world::Cell(30, 0, -2)),
        .values = {{"box", world::convert_to_metres({1, 4, 4})}},
    });
}

std::ptrdiff_t count_balls(const std::vector<sim::ObjectInfo>& objects) {
    return std::ranges::count(objects, "ball", &sim::ObjectInfo::kind);
}

// Also false if there is not exactly one ball.
bool is_ball_held_by(const sim::Simulation& simulation, sim::CharacterId who) {
    return count_balls(simulation.get_objects()) == 1 &&
           count_balls(simulation.get_held_objects(who)) == 1;
}

bool is_ball_on_ground(const sim::Simulation& simulation) {
    const std::vector<sim::ObjectInfo> all = simulation.get_objects();
    const auto ball = std::ranges::find(all, "ball", &sim::ObjectInfo::kind);
    return count_balls(all) == 1 && !ball->owner;
}

// Presses `use` on every other tick.
sim::Input walk_west_and_use(int tick) {
    sim::Input input = sim::make_push_input(-1.0F, 0.0F);
    if (tick % 2 == 0) {
        sim::push_control(input, sim::kUseControl);
    }
    return input;
}

// A client that only follows. Messages take `kAway` ticks each way.
struct Followed {
    static constexpr std::uint64_t kAway = 5;

    Followed(session::Server& host, std::shared_ptr<session::Link> to)
        : link(std::move(to)), told(host.get_simulation().get_tick()), seen(told) {}

    // The first message with the tick `lost` does not arrive. With `dark`,
    // nothing arrives.
    void run_both(session::Server& host, timing::Tick lost, bool dark) {
        host.run_tick();
        const timing::Tick now = host.get_simulation().get_tick();
        for (const session::HostMessage& each : link->to_client) {
            if (const auto* ticked = std::get_if<session::TickUpdate>(&each)) {
                tellings += 1;
                times[ticked->tick] += 1;
                if (!dark && (ticked->tick != lost || times[ticked->tick] > 1)) {
                    coming[now + kAway].push_back(ticked->tick);
                }
            }
        }
        link->to_client.clear();
        for (const timing::Tick tick : coming[now]) {
            has.insert(tick);
            seen = std::max(seen, tick);
        }
        while (has.contains(told + 1)) {
            told = told + 1;
        }
        if (!dark) {
            saying[now + kAway] = {.received = told, .predicted = told, .newest = seen};
        }
        if (const auto said = saying.find(now); said != saying.end()) {
            link->to_host.emplace_back(said->second);
        }
    }

    [[nodiscard]] bool has_caught_up(const session::Server& host) const {
        return told + kAway == host.get_simulation().get_tick();
    }

    std::shared_ptr<session::Link> link;
    // The ticks on their way to the client, and its reports on their way to the
    // host, by when they arrive.
    std::map<timing::Tick, std::vector<timing::Tick>> coming;
    std::map<timing::Tick, session::FollowProgress> saying;
    std::set<timing::Tick> has;
    // Has every tick up to `told`. `seen` is the newest it has.
    timing::Tick told;
    timing::Tick seen;
    // The number of times each tick was sent.
    std::map<timing::Tick, int> times;
    std::uint64_t tellings = 0;
};

// A lost tick is sent again after a round trip, together with a few that have
// been waited for as long.
void check_resent_ticks() {
    session::Server host(
        game::create_host(make_floor_level(), std::nullopt, nullptr, check::get_scripts(), false));
    static_cast<void>(receive_all(host));
    const std::shared_ptr<session::Link> link = host.connect();
    link->to_host.emplace_back(session::Follow{.resend = true});
    host.receive_messages();
    Followed client(host, link);
    for (int tick = 0; tick < 200; ++tick) {
        client.run_both(host, {}, false);
    }
    expect(client.tellings == 200 && client.has_caught_up(host),
           "a distant client gets each tick once when nothing is lost");
    const timing::Tick lost = host.get_simulation().get_tick() + 20;
    for (int tick = 0; tick < 100; ++tick) {
        client.run_both(host, lost, false);
    }
    expect(client.times[lost] == 2 && client.has_caught_up(host) &&
               client.tellings - 300 <= 2 * ((2 * Followed::kAway) + 3),
           "lost ticks are sent again, with no more than a round trip's worth of others");
    const std::uint64_t before = client.tellings;
    for (int tick = 0; tick < 120; ++tick) {
        client.run_both(host, {}, true);
    }
    const std::uint64_t dark = client.tellings - before;
    for (int tick = 0; tick < 60; ++tick) {
        client.run_both(host, {}, false);
    }
    expect(dark < 300 && client.has_caught_up(host),
           "a silent client is sent little until it answers, and then everything it missed");
}

void check_shared_level() {
    world::Level level = make_floor_level();
    put_ball_and_gate(level);
    session::Server host(
        game::create_host(std::move(level), std::nullopt, nullptr, check::get_scripts(), false));
    Follower follower(host);
    static_cast<void>(receive_all(host));
    static_cast<void>(
        send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}}));
    const Heard second =
        send_request(host, game::Join{.seat = {2}, .character = std::nullopt, .name = {}});
    static_cast<void>(send_request(host, game::Leave{.seat = {1}}));
    const Heard back =
        send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    if (second.welcomes.empty() || back.welcomes.empty()) {
        expect(false, "two players join a level with a ball");
        return;
    }
    const sim::CharacterId stander = second.welcomes.front().character;
    const sim::CharacterId taker = back.welcomes.front().character;
    const sim::Simulation& simulation = host.get_simulation();
    expect(measure_distance(simulation.get_character(taker).feet,
                            simulation.get_character(stander).feet) > 1.0F,
           "a player who joins after another left does not start inside the others");
    for (int tick = 0; tick < 40 && !is_ball_held_by(simulation, taker); ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = {1}, .input = walk_west_and_use(tick), .tick = {}});
        host.run_tick();
    }
    static_cast<void>(send_request(
        host, game::MoveCharacter{.seat = {2}, .feet = simulation.get_character(stander).feet}));
    host.run_tick();
    host.run_tick();
    expect(is_ball_held_by(simulation, taker) && !is_ball_on_ground(simulation),
           "removing one player does not affect a ball that another holds");
    static_cast<void>(send_request(host, game::Leave{.seat = {1}}));
    expect(count_balls(simulation.get_objects()) == 0, "a ball leaves the level with its holder");
    for (int tick = 0; tick < 10; ++tick) {
        host.run_tick();
    }
    expect(follower.is_in_step(host) && follower.ticks > 5,
           "the follower matches the host after a ball is taken and leaves");
}

// `at_once` is about the client's simulation, and `then` about the host's.
// `times` is out of `kTimes` requests.
struct Rung {
    static constexpr int kTimes = 40;
    bool at_once = false;
    bool then = false;
    double times = 0.0;
    bool put_down = false;
};

Rung use_from_afar(const session::LagOptions& setup) {
    world::Level level = make_floor_level();
    put_ball_and_gate(level);
    level.objects.push_back({
        .kind = "bell",
        .position = world::add_offset(level.start, {0.0F, 0.0F, 1.0F}),
        .values = {},
    });
    session::Server host(
        game::create_host(std::move(level), std::nullopt, nullptr, check::get_scripts(), false));
    static_cast<void>(receive_all(host));
    Far far(host, setup);
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    const auto turns = [&](int count) {
        for (int tick = 0; tick < count; ++tick) {
            far.run_both(host);
        }
    };
    turns(150);
    const auto found = [&](std::string_view kind) {
        const std::vector<sim::ObjectInfo> all = host.get_simulation().get_objects();
        const auto at = std::ranges::find(all, kind, &sim::ObjectInfo::kind);
        return at != all.end() ? at->id : sim::ObjectId();
    };
    const sim::ObjectId bell = found("bell");
    if (far.welcomes.size() != 1 || !bell || far.ahead.get_simulation() == nullptr) {
        return {};
    }
    const sim::CharacterId who = far.welcomes.front().character;
    // After a metre's walk the ball is nearer than the bell.
    const sim::Input west = sim::make_push_input(-1.0F, 0.0F);
    const sim::Input east = sim::make_push_input(1.0F, 0.0F);
    const sim::Input use = sim::make_input({sim::kUseControl});
    // With no input, the host would repeat the last one for a while.
    const auto rest = [&](int count) {
        for (int tick = 0; tick < count; ++tick) {
            far.run_both(host, {{{1}, sim::Input{}}});
        }
    };
    Rung rung;
    for (int tick = 0; tick < 10; ++tick) {
        far.run_both(host, {{{1}, west}});
    }
    rest(30);
    far.run_both(host, {{{1}, use}});
    rung.at_once = is_ball_held_by(*far.ahead.get_simulation(), who) &&
                   is_ball_on_ground(host.get_simulation());
    rest(30);
    rung.then = is_ball_held_by(host.get_simulation(), who);
    // Back again, to the bell.
    for (int tick = 0; tick < 10; ++tick) {
        far.run_both(host, {{{1}, east}});
    }
    rest(30);
    for (int tick = 0; tick < 3; ++tick) {
        far.run_both(host, {{{1}, sim::make_push_input(0.0F, 1.0F)}});
    }
    rest(30);
    for (int tick = 0; tick < Rung::kTimes * 7; ++tick) {
        far.run_both(host, {{{1}, tick % 7 == 0 ? use : sim::Input{}}});
    }
    turns(60);
    const sim::Value* value = host.get_simulation().get_value(bell, "rung");
    const double* times = value != nullptr ? std::get_if<double>(value) : nullptr;
    rung.times = times != nullptr ? *times : 0.0;
    far.lag.get_link()->to_host.emplace_back(game::AskCharacter{
        .seat = {1},
        .name = "drop",
        .values = {{"object", found("ball")}},
    });
    turns(30);
    rung.put_down = is_ball_on_ground(host.get_simulation());
    return rung;
}

void check_used_once() {
    const Rung far = use_from_afar({.delay = 4, .jitter = 0, .loss = 0.0F, .seed = 5});
    expect(far.at_once && far.then,
           "a player's use of an object happens at once on the client, and then on the host");
    expect(far.times == Rung::kTimes, "each request to use an object happens once");
    expect(far.put_down, "an object put down is in the same place on the client and the host");
    const Rung lossy = use_from_afar({.delay = 4, .jitter = 2, .loss = 0.1F, .seed = 5});
    expect(lossy.times <= Rung::kTimes && lossy.times >= Rung::kTimes * 0.9,
           "no request happens twice on a connection that loses and reorders packets");
}

void check_prediction_alone() {
    session::Server host(
        game::create_host(make_floor_level(), std::nullopt, nullptr, check::get_scripts(), false));
    static_cast<void>(receive_all(host));
    Far far(host, {.delay = 3, .jitter = 0, .loss = 0.0F, .seed = 1});
    for (int tick = 0; tick < 20; ++tick) {
        far.run_both(host);
    }
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 100; ++tick) {
        far.run_both(host);
    }
    expect(far.welcomes.size() == 1 && far.ahead.get_simulation() != nullptr,
           "a distant client follows the host and has a player join");
    if (far.welcomes.empty() || far.ahead.get_simulation() == nullptr) {
        return;
    }
    const sim::CharacterId who = far.welcomes.front().character;
    const std::uint64_t ahead_by =
        far.ahead.get_stats().predicted - host.get_simulation().get_tick();
    expect(ahead_by >= 5 && ahead_by <= 8,
           "the client stays slightly further ahead than a request takes to reach the host");
    // The client's own simulation reacts at once, and the host's not yet.
    const world::Position before = far.ahead.get_simulation()->get_character(who).feet;
    const world::Position hosts = host.get_simulation().get_character(who).feet;
    far.run_both(host, {{{1}, sim::make_push_input(1.0F, 0.0F)}});
    far.run_both(host, {{{1}, sim::make_push_input(1.0F, 0.0F)}});
    expect(world::get_offset(before, far.ahead.get_simulation()->get_character(who).feet).x >
                   0.02F &&
               measure_distance(hosts, host.get_simulation().get_character(who).feet) < 0.001F,
           "a player's input takes effect on the client before the host receives it");
    const session::PredictionStats settled = far.ahead.get_stats();
    const timing::Tick from = host.get_simulation().get_tick() + 1;
    for (int tick = 0; tick < 240; ++tick) {
        far.run_both(host, {{{1}, walk_square(tick, 40)}});
    }
    const session::PredictionStats after = far.ahead.get_stats();
    const Far::Alike alike = far.compare_ticks(from);
    expect(after.repeated_ticks == settled.repeated_ticks && after.mismatches == 0 && alike.all &&
               alike.ticks >= 230,
           "with nobody else there every predicted tick is right");
    expect(measure_distance(hosts, host.get_simulation().get_character(who).feet) > 0.5F ||
               host.get_simulation().get_character(who).velocity.x != 0.0F,
           "the host moves the character as requested");
}

void check_prediction_together() {
    session::Server host(
        game::create_host(make_floor_level(), std::nullopt, nullptr, check::get_scripts(), false));
    static_cast<void>(receive_all(host));
    static_cast<void>(
        send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}}));
    Far far(host, {.delay = 2, .jitter = 2, .loss = 0.2F, .seed = 7});
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 100; ++tick) {
        far.run_both(host);
    }
    expect(far.welcomes.size() == 1, "a client with a bad connection has a player join");
    if (far.welcomes.empty()) {
        return;
    }
    const sim::CharacterId who = far.welcomes.front().character;
    const world::Position from = host.get_simulation().get_character(who).feet;
    float gone = 0.0F;
    for (int tick = 0; tick < 600; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = {1}, .input = walk_square(tick, 25), .tick = {}});
        far.run_both(host, {{{1}, walk_square(tick + 60, 30)}});
        gone =
            std::max(gone, measure_distance(from, host.get_simulation().get_character(who).feet));
    }
    const session::PredictionStats busy = far.ahead.get_stats();
    // A tick may be lost three or four times in a row, a round trip each. That
    // is about a second, and the client waits at two.
    expect(busy.mismatches == 0 && busy.wrong_guesses > 10 &&
               busy.repeated_ticks > busy.wrong_guesses && gone > 1.5F && far.furthest < 90,
           "the client rolls back when it guessed another player wrongly, and matches the host");
    for (int tick = 0; tick < 100; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = {1}, .input = {}, .tick = {}});
        far.run_both(host, {{{1}, {}}});
    }
    // Everyone has stood still for a while, so predictions should be right
    // again.
    const timing::Tick quiet = host.get_simulation().get_tick() + 1;
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = {1}, .input = {}, .tick = {}});
        far.run_both(host, {{{1}, {}}});
    }
    const Far::Alike alike = far.compare_ticks(quiet);
    expect(far.ahead.get_stats().mismatches == 0 && alike.all && alike.ticks >= 40,
           "when nothing moves, the client predicts exactly what the host does");
    // After eleven seconds of silence the host stops sending. The client then
    // asks to follow again.
    for (int tick = 0; tick < 660; ++tick) {
        far.lag.advance();
        host.run_tick();
    }
    for (int tick = 0; tick < 200; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = {1}, .input = walk_square(tick, 25), .tick = {}});
        far.run_both(host, {{{1}, {}}});
    }
    const session::PredictionStats again = far.ahead.get_stats();
    expect(again.mismatches == 0 && host.get_simulation().get_tick() - again.confirmed < 20 &&
               far.ahead.get_confirmed_simulation()->hash() != 0,
           "a client that the host stopped sending to can follow again");
}

// Another player's wrongly guessed input only matters if it changes something.
void check_camera_guesses() {
    session::Server host(
        game::create_host(make_floor_level(), std::nullopt, nullptr, check::get_scripts(), false));
    static_cast<void>(
        send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}}));
    Far far(host, {.delay = 4, .jitter = 0, .loss = 0.0F, .seed = 1});
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 100; ++tick) {
        far.run_both(host);
    }
    int now = 0;
    // The other player's push, and how fast their camera turns by itself and by
    // hand. Returns the ticks that were predicted again after the first 60.
    const auto count_repeated_ticks = [&](float push, float turn_itself, float turn_by_hand) {
        std::uint64_t settled = 0;
        for (int tick = 0; tick < 180; ++tick) {
            now += 1;
            const float by_hand = turn_by_hand * static_cast<float>(now);
            sim::Input input;
            sim::set_control(input, sim::kMoveControl, {0.0F, push, 0.0F});
            sim::set_control(input, "camera",
                             {0.1F + (turn_itself * static_cast<float>(now)) + by_hand,
                              0.1F + (0.001F * static_cast<float>(now % 90)), 0.1F + by_hand});
            host.get_link()->to_host.emplace_back(
                session::Input{.seat = {1}, .input = input, .tick = {}});
            far.run_both(host);
            if (tick == 60) {
                settled = far.ahead.get_stats().repeated_ticks;
            }
        }
        return far.ahead.get_stats().repeated_ticks - settled;
    };
    expect(count_repeated_ticks(0.0F, 0.0F, 0.001F) == 0,
           "a player who looks around while standing causes no rollbacks");
    expect(count_repeated_ticks(0.5F, 0.0005F, 0.0F) == 0,
           "a camera that turns by itself behind a running player causes no rollbacks");
    expect(count_repeated_ticks(0.5F, 0.0F, 0.0005F) > 100,
           "a player who steers by turning the camera causes rollbacks");
    static_cast<void>(count_repeated_ticks(0.0F, 0.0F, 0.001F));
    const timing::Tick from = host.get_simulation().get_tick() + 1;
    static_cast<void>(count_repeated_ticks(0.0F, 0.0F, 0.001F));
    const Far::Alike alike = far.compare_ticks(from);
    expect(far.ahead.get_stats().mismatches == 0 && alike.all && alike.ticks >= 170,
           "ticks that were not predicted again are the same as the host's");
}

// The client makes the dungeon for itself, from the host's recipe.
void check_messages_as_bytes() {
    const game::Recipe recipe = game::make_first_dungeon_recipe();
    std::optional<game::Level> made = game::make_level(recipe, {}, check::get_scripts());
    expect(made.has_value(), "the first dungeon is generated");
    if (!made) {
        return;
    }
    session::Server host(game::create_host(std::move(made->level), std::nullopt, nullptr,
                                           check::get_scripts(), false, recipe));
    static_cast<void>(receive_all(host));
    Far far(host, {.delay = 2, .jitter = 1, .loss = 0.1F, .seed = 5},
            std::make_unique<session::MessageReader>(""));
    std::deque<session::ClientMessage>& asks = far.lag.get_link()->to_host;
    asks.emplace_back(game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 60; ++tick) {
        far.run_both(host);
    }
    // The seat is taken, and this host keeps no accounts.
    asks.emplace_back(game::Join{.seat = {1}, .character = sim::CharacterId{7}, .name = {}});
    asks.emplace_back(game::ListCharacters{.seat = {1}});
    asks.emplace_back(game::Login{.seat = {2}, .name = "ann", .proof = {4, 5, 6}});
    // Joins while the character is running, so the simulation's state is sent
    // as bytes.
    std::unique_ptr<Far> late;
    for (int tick = 0; tick < 200; ++tick) {
        if (tick == 110) {
            late = std::make_unique<Far>(host,
                                         session::LagOptions{.delay = 1, .jitter = 0, .loss = 0.0F},
                                         std::make_unique<session::MessageReader>(""));
        }
        far.run_tick({{{1}, walk_square(tick, 25)}});
        if (late) {
            late->run_tick();
        }
        host.run_tick();
    }
    expect(far.welcomes.size() == 1 && far.refusals == 1 && far.listed == 1 && far.denied == 1,
           "requests and messages are written to bytes and read back");
    expect(late->ahead.get_stats().mismatches == 0 &&
               late->ahead.get_stats().confirmed > timing::Tick{240} &&
               late->lag.get_traffic().unreadable == 0,
           "a client that joins while a character runs starts from the host's state");
    if (far.welcomes.empty()) {
        return;
    }
    asks.emplace_back(game::SetMode{.seat = {1}, .mode = sim::kFlying, .on = true});
    for (int tick = 0; tick < 30; ++tick) {
        far.run_both(host, {{{1}, sim::make_input({sim::kJumpControl})}});
    }
    asks.emplace_back(game::MoveCharacter{.seat = {1}, .feet = far.welcomes.front().start});
    for (int tick = 0; tick < 30; ++tick) {
        far.run_both(host, {{{1}, sim::make_push_input(1.0F, 0.0F)}});
    }
    asks.emplace_back(game::Leave{.seat = {1}});
    for (int tick = 0; tick < 30; ++tick) {
        far.run_both(host);
    }
    const session::PredictionStats stats = far.ahead.get_stats();
    const session::LaggedLink::Traffic& crossed = far.lag.get_traffic();
    expect(crossed.unreadable == 0 && crossed.messages > 1000 && stats.mismatches == 0 &&
               stats.confirmed > timing::Tick{300} && far.ahead.get_simulation() != nullptr &&
               far.ahead.get_simulation()->get_characters().empty(),
           "a simulation that gets only bytes matches the host on every tick");
    session::MessageReader reading("");
    // Only sent in a world, so the dungeon does not cover it.
    const session::HostMessage gone = game::PlaceHidden{.id = {4}};
    const std::optional<session::HostMessage> back = reading.decode(session::encode_message(gone));
    expect(back && std::holds_alternative<game::PlaceHidden>(*back) &&
               std::get<game::PlaceHidden>(*back).id == sim::ObjectId{4} &&
               !reading.decode("not a record") &&
               !session::decode_client_message(session::encode_message(gone)) &&
               session::encode_message(session::HostMessage(game::WorldInfo{})).empty(),
           "bytes that are not a request or a message are refused");
}

using hostcheck::End;
using hostcheck::Wires;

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

void check_transport() {
    const game::Recipe recipe = game::make_first_dungeon_recipe();
    std::optional<game::Level> made = game::make_level(recipe, {}, check::get_scripts());
    if (!made) {
        expect(false, "the first dungeon is generated, for clients on other machines");
        return;
    }
    session::Server host(game::create_host(std::move(made->level), std::nullopt, nullptr,
                                           check::get_scripts(), false, recipe));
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
    expect(one.ahead.get_stats().mismatches == 0 &&
               host.get_simulation().get_tick() - one.ahead.get_stats().confirmed < 20,
           "a client that was silent for a few seconds catches up");
    // After ten seconds of silence, the client's players leave.
    two_there = false;
    for (int tick = 0; tick < 700; ++tick) {
        turn(walk_square(tick, 25), {});
    }
    expect(host.count_players() == 1 && hosting.count_clients() == 1 &&
               one.ahead.get_stats().mismatches == 0 &&
               one.ahead.get_simulation()->get_characters().size() == 1,
           "the players of a client that leaves are removed, and the other client sees it");
}

void check_flying() {
    session::Server host(
        game::create_host(make_floor_level(), std::nullopt, nullptr, check::get_scripts(), false));
    Follower follower(host);
    static_cast<void>(receive_all(host));
    const Heard first =
        send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    const Heard second =
        send_request(host, game::Join{.seat = {2}, .character = std::nullopt, .name = {}});
    if (first.welcomes.empty() || second.welcomes.empty()) {
        expect(false, "two players join a level, one of whom will fly");
        return;
    }
    const sim::CharacterId walker = first.welcomes.front().character;
    const sim::CharacterId flier = second.welcomes.front().character;
    const sim::Simulation& simulation = host.get_simulation();
    const world::Position from = simulation.get_character(walker).feet;
    // This is 1.2 m east of the walker, who walks east through it.
    const world::Position stood = simulation.get_character(flier).feet;
    static_cast<void>(
        send_request(host, game::SetMode{.seat = {2}, .mode = sim::kFlying, .on = true}));
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = {1}, .input = sim::make_push_input(1.0F, 0.0F), .tick = {}});
        host.run_tick();
    }
    expect(world::get_offset(from, simulation.get_character(walker).feet).x > 3.0F &&
               measure_distance(simulation.get_character(flier).feet, stood) < 0.01F,
           "a flying character collides with nobody and does not fall");
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = {2}, .input = sim::make_input({sim::kJumpControl}), .tick = {}});
        host.run_tick();
    }
    const float risen = world::get_offset(stood, simulation.get_character(flier).feet).y;
    // Flying is 20 m a second (checks/small_game/kinds/character.luau).
    expect(std::abs(risen - 20.0F) < 0.5F && follower.is_in_step(host),
           "a flying character rises at the flying speed, and the follower matches");
    static_cast<void>(
        send_request(host, game::SetMode{.seat = {2}, .mode = sim::kFlying, .on = false}));
    for (int tick = 0; tick < 240; ++tick) {
        host.run_tick();
    }
    expect(std::abs(world::get_offset(stood, simulation.get_character(flier).feet).y) < 0.1F &&
               follower.is_in_step(host),
           "a character that stops flying falls to the ground");
    const world::Position down = world::add_offset(stood, {0.0F, 0.0F, 3.0F});
    static_cast<void>(send_request(host, game::MoveCharacter{.seat = {2}, .feet = down}));
    expect(measure_distance(simulation.get_character(flier).feet, down) < 0.01F,
           "a character can be moved to any place");
    host.run_tick();
    expect(follower.is_in_step(host) && follower.ticks == 361,
           "the follower has the moved character in the same place");
}

// Takes every message off the link.
std::size_t count_looks(session::Link& link) {
    std::size_t looks = 0;
    for (; !link.to_client.empty(); link.to_client.pop_front()) {
        const session::HostMessage& each = link.to_client.front();
        if (const auto* began = std::get_if<session::FollowStarted>(&each)) {
            looks += began->looks.size();
        } else if (const auto* ticked = std::get_if<session::TickUpdate>(&each)) {
            looks += ticked->looks.size();
        }
    }
    return looks;
}

// A look is not part of the simulation. The host passes it on to the clients
// that hold the player's part, when it changes.
void check_looks() {
    session::Server host(
        game::create_host(make_floor_level(), std::nullopt, nullptr, check::get_scripts(), false));
    static_cast<void>(receive_all(host));
    const Heard in =
        send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    if (in.welcomes.empty()) {
        expect(false, "a player joins a level, to look at an object");
        return;
    }
    const world::Position at =
        host.get_simulation().get_character(in.welcomes.front().character).feet;
    const world::Position eye = world::add_offset(at, {1.2345F, 2.5F, -4.0F});
    expect(measure_distance(game::get_position(game::make_spot(eye)), eye) < 0.004F,
           "a sent position is accurate to 1/256 m on each axis");
    game::Look look{
        .eye = game::make_spot(eye),
        .aim = game::make_spot(at),
        .extra_fov = 120,
        .behind_portal = false,
        .jumped = true,
    };
    static_cast<void>(send_request(host, session::LookUpdate{.seat = {1}, .look = look}));
    host.run_tick();
    host.get_link()->to_host.emplace_back(session::Follow{.resend = false});
    // This client's player starts beside the first, so it should be sent the
    // same look.
    const std::shared_ptr<session::Link> other = host.connect();
    other->to_host.emplace_back(session::Follow{.resend = false});
    other->to_host.emplace_back(game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    host.run_tick();
    std::vector<session::CharacterLook> began;
    std::size_t others = 0;
    session::MessageReader reading("");
    bool as_bytes = true;
    const auto take = [&] {
        others += count_looks(*other);
        std::vector<session::CharacterLook> looks;
        std::deque<session::HostMessage>& told = sort_messages(host.get_link()).following;
        for (; !told.empty(); told.pop_front()) {
            const session::HostMessage& each = told.front();
            if (const auto* start = std::get_if<session::FollowStarted>(&each)) {
                began = start->looks;
            } else if (const auto* ticked = std::get_if<session::TickUpdate>(&each)) {
                looks.insert(looks.end(), ticked->looks.begin(), ticked->looks.end());
                const std::optional<session::HostMessage> back =
                    reading.decode(session::encode_message(each));
                const auto* read = back ? std::get_if<session::TickUpdate>(&*back) : nullptr;
                as_bytes =
                    as_bytes && read != nullptr && read->looks.size() == ticked->looks.size();
                for (std::size_t i = 0; as_bytes && i < read->looks.size(); ++i) {
                    as_bytes = read->looks[i].look == ticked->looks[i].look;
                }
            }
        }
        return looks;
    };
    const std::size_t since = take().size();
    expect(began.size() == 1 && began.front().character == in.welcomes.front().character &&
               began.front().look == look && since == 0,
           "a new client is told how its players look, once until it changes");
    look.aim = game::make_spot(world::add_offset(at, {0.5F, 0.0F, 0.0F}));
    look.jumped = false;
    const std::uint64_t hash = host.get_simulation().hash();
    static_cast<void>(send_request(host, session::LookUpdate{.seat = {1}, .look = look}));
    expect(host.get_simulation().hash() == hash, "how a player looks does not change the world");
    host.run_tick();
    const std::vector<session::CharacterLook> changed = take();
    host.run_tick();
    expect(changed.size() == 1 && changed.front().look == look && take().empty() && as_bytes,
           "a changed look is sent once with the next tick, and is read back from bytes");
    expect(host.count_players() == 2 && others == 2,
           "a client is told how a player near its own looks, at first and after each change");
    const Heard gone = send_request(host, game::Leave{.seat = {1}});
    const Heard nobody = send_request(host, game::Leave{.seat = {1}});
    expect(gone.left.size() == 1 && gone.left.front().seat == session::Seat{1} &&
               nobody.left.empty(),
           "a player who leaves is told so, and an empty seat is not");
}

void check_level() {
    session::Server host(
        game::create_host(make_floor_level(), std::nullopt, nullptr, check::get_scripts(), false));
    Follower early(host);
    expect(receive_all(host).worlds == 1, "the host sends the world first");
    const Heard first =
        send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    const Heard second =
        send_request(host, game::Join{.seat = {2}, .character = std::nullopt, .name = {}});
    expect(first.welcomes.size() == 1 && second.welcomes.size() == 1 &&
               first.welcomes.front().number == sim::CharacterId{1} &&
               second.welcomes.front().number == sim::CharacterId{2} &&
               first.welcomes.front().seat == session::Seat{1} &&
               second.welcomes.front().seat == session::Seat{2} &&
               first.welcomes.front().character != second.welcomes.front().character,
           "two players join, each with a new character, a seat and a number");
    if (first.welcomes.empty() || second.welcomes.empty()) {
        return;
    }
    const sim::CharacterId walker = first.welcomes.front().character;
    const sim::CharacterId stander = second.welcomes.front().character;
    expect(send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}})
                       .refused.size() == 1 &&
               send_request(host,
                            game::Join{.seat = {3}, .character = sim::CharacterId{2}, .name = {}})
                       .refused.size() == 1 &&
               host.count_players() == 2,
           "a taken seat and an unknown character are refused");

    // They start 1.2 m apart. The first walks into the second, and then the
    // second walks away.
    const world::Position stood = host.get_simulation().get_character(stander).feet;
    for (int tick = 0; tick < 90; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = {1}, .input = sim::make_push_input(1.0F, 0.0F), .tick = {}});
        host.run_tick();
    }
    const float short_of =
        world::get_offset(host.get_simulation().get_character(walker).feet, stood).x;
    expect(short_of > (2.0F * sim::kCharacterRadius) - 0.01F && short_of < 0.9F &&
               measure_distance(stood, host.get_simulation().get_character(stander).feet) < 0.01F,
           "each character follows its own player's input, and one blocks another");
    Follower late(host, true);
    const world::Position waited = host.get_simulation().get_character(walker).feet;
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = {2}, .input = sim::make_push_input(1.0F, 0.0F), .tick = {}});
        host.run_tick();
    }
    // The first was still pushing, so it may slide a little.
    expect(world::get_offset(stood, host.get_simulation().get_character(stander).feet).x > 4.0F &&
               measure_distance(waited, host.get_simulation().get_character(walker).feet) < 0.5F,
           "a character without input comes to rest");
    static_cast<void>(send_request(host, game::Leave{.seat = {1}}));
    expect(host.count_players() == 1 &&
               send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}})
                       .welcomes.size() == 1,
           "a player who leaves is removed, and the seat is free again");
    // Requests that only a broken client would make.
    const sim::CharacterId back = host.get_simulation().get_characters().front();
    const world::Position stands = host.get_simulation().get_character(back).feet;
    world::Position nowhere = stands;
    nowhere.offset.x = std::numeric_limits<float>::quiet_NaN();
    const std::size_t before = host.count_players();
    const sim::CharacterId highest{~std::uint64_t{0}};
    expect(send_request(host, game::Join{.seat = {7}, .character = highest, .name = {}})
                       .refused.size() == 1 &&
               send_request(host,
                            game::Join{.seat = {7}, .character = sim::CharacterId{0}, .name = {}})
                       .refused.size() == 1 &&
               host.count_players() == before,
           "a character number that is not saved is refused");
    static_cast<void>(send_request(host, game::MoveCharacter{.seat = {1}, .feet = nowhere}));
    static_cast<void>(send_request(host, game::MoveCharacter{.seat = {2}, .feet = nowhere}));
    expect(measure_distance(stands, host.get_simulation().get_character(back).feet) < 0.001F,
           "a character with an impossible position is not placed there");
    host.run_tick();
    expect(early.is_in_step(host) && late.is_in_step(host) && early.ticks == 151 &&
               late.ticks == 61,
           "a simulation that gets only the host's messages matches it on every tick");
}

// The host's answers to a client that is not its own.
struct Answered {
    std::vector<game::Welcome> welcomes;
    int refused = 0;
    std::string why;
    std::optional<std::vector<game::CharacterInfo>> listed;
    std::optional<game::LoginAccepted> logged_in;
    int denied = 0;
    int waits = 0;
    std::optional<game::AccountsInfo> accounts;
};

Answered ask(session::Server& host, session::Link& link, std::vector<session::ClientMessage> asks) {
    for (session::ClientMessage& each : asks) {
        link.to_host.push_back(std::move(each));
    }
    host.receive_messages();
    Answered all;
    for (; !link.to_client.empty(); link.to_client.pop_front()) {
        const session::HostMessage& each = link.to_client.front();
        if (const auto* welcome = std::get_if<game::Welcome>(&each)) {
            all.welcomes.push_back(*welcome);
        } else if (const auto* no = std::get_if<game::JoinRefused>(&each)) {
            all.refused += 1;
            all.why = no->reason;
        } else if (const auto* list = std::get_if<game::CharacterList>(&each)) {
            all.listed = list->characters;
        } else if (const auto* in = std::get_if<game::LoginAccepted>(&each)) {
            all.logged_in = *in;
        } else if (const auto* denied = std::get_if<game::LoginDenied>(&each)) {
            all.denied += 1;
            all.waits += denied->wait ? 1 : 0;
        } else if (const auto* accounts = std::get_if<game::AccountsInfo>(&each)) {
            all.accounts = *accounts;
        }
    }
    return all;
}

// Opens a world twice, with nothing saved in between.
void check_unsaved_world(const std::shared_ptr<const land::MapLand>& map,
                         const std::filesystem::path& keep) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    account::Realm realm{};
    if (const std::optional<game::OpenedWorld> begun = game::open_world(*map, setup)) {
        realm = begun->state.realm;
    }
    const std::optional<game::OpenedWorld> again = game::open_world(*map, setup);
    expect(again && again->state.realm == realm, "a new world opens as the same world again");
}

void check_accounts(const std::shared_ptr<const land::MapLand>& map,
                    const std::filesystem::path& keep) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    account::Realm realm{};
    account::Proof ann{};
    sim::CharacterId anns;
    {
        std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
        if (!opened) {
            expect(false, "a world is created, for accounts");
            return;
        }
        session::Server host(game::create_host(std::move(opened->level), std::move(opened->state),
                                               map, check::get_scripts(), false));
        const std::shared_ptr<session::Link> one = host.connect();
        const std::shared_ptr<session::Link> two = host.connect();
        const Answered first = ask(host, *one, {});
        expect(first.accounts && first.accounts->enabled &&
                   ask(host, *host.get_link(), {}).accounts.value_or(game::AccountsInfo()).enabled,
               "a host with a saved world tells every client that it has accounts");
        if (!first.accounts) {
            return;
        }
        realm = first.accounts->realm;
        const Answered early = ask(host, *one,
                                   {
                                       game::ListCharacters{.seat = {1}},
                                       game::Join{.seat = {1}, .character = {}, .name = "Ann"},
                                   });
        expect(early.refused == 1 && early.listed && early.listed->empty() &&
                   host.count_players() == 0,
               "a seat that has not logged in has no characters and cannot join");
        // To a client, a host with the same realm but another key is another
        // realm.
        const account::HostKey here{1};
        const account::HostKey there{2};
        expect(account::make_client_realm(realm, here) == account::make_client_realm(realm, here) &&
                   account::make_client_realm(realm, here) !=
                       account::make_client_realm(realm, there) &&
                   account::make_client_realm(realm, here) != realm,
               "a client sees a different realm for each host key");
        ann = account::make_proof(realm, "ann", "a password of ann's");
        // The host only compares proofs, so any will do.
        const account::Proof bob{7, 7, 7};
        const Answered made =
            ask(host, *one, {game::Login{.seat = {1}, .name = "Ann", .proof = ann}});
        expect(made.logged_in && made.logged_in->name == "ann" &&
                   made.logged_in->seat == session::Seat{1} &&
                   ask(host, *two, {game::Login{.seat = {1}, .name = "x", .proof = bob}}).denied ==
                       1,
               "an unknown name creates an account, and an invalid name is refused");
        const Answered joined = ask(host, *one,
                                    {
                                        game::Join{.seat = {1}, .character = {}, .name = "Ann"},
                                        game::ListCharacters{.seat = {1}},
                                    });
        expect(joined.welcomes.size() == 1 && joined.listed && joined.listed->size() == 1 &&
                   joined.listed->front().name == "Ann",
               "an account's player joins with a new character, which belongs to the account");
        if (joined.welcomes.empty()) {
            return;
        }
        anns = joined.welcomes.front().number;
        const Answered other =
            ask(host, *two, {game::Login{.seat = {1}, .name = "bob", .proof = bob}});
        const Answered kept_out = ask(host, *two,
                                      {
                                          game::ListCharacters{.seat = {1}},
                                          game::Join{.seat = {1}, .character = anns, .name = {}},
                                      });
        expect(other.logged_in && kept_out.refused == 1 && kept_out.listed &&
                   kept_out.listed->empty() &&
                   ask(host, *two, {game::Join{.seat = {1}, .character = {}, .name = "ANN"}}).why ==
                       game::JoinRefused::kNameTaken,
               "another account cannot see or play that character, or use its name");
        // A second player on the same machine, with an account of their own.
        const Answered beside = ask(host, *one,
                                    {
                                        game::Login{.seat = {2}, .name = "bob", .proof = bob},
                                        game::Join{.seat = {2}, .character = {}, .name = "Bo"},
                                        game::ListCharacters{.seat = {2}},
                                    });
        const Answered anns_still = ask(host, *one, {game::ListCharacters{.seat = {1}}});
        const Answered from_home = ask(host, *two, {game::ListCharacters{.seat = {1}}});
        expect(beside.logged_in && beside.welcomes.size() == 1 && beside.listed &&
                   beside.listed->size() == 1 && beside.listed->front().name == "Bo" &&
                   anns_still.listed && anns_still.listed->size() == 1 && from_home.listed &&
                   from_home.listed->size() == 1 && from_home.listed->front().in_use,
               "two seats of one client have their own accounts, and a character belongs to its "
               "account on any client");
        const account::Proof wrong{9};
        expect(
            ask(host, *one, {game::Login{.seat = {2}, .name = "ann", .proof = ann}}).denied == 1 &&
                ask(host, *one, {game::Login{.seat = {3}, .name = "bob", .proof = wrong}}).denied ==
                    1 &&
                ask(host, *one, {game::ListCharacters{.seat = {2}}}).listed.value_or({}).size() ==
                    1,
            "a seat in use cannot log in to another account");
        // Logs in and leaves without joining.
        const Answered sat = ask(host, *one,
                                 {
                                     game::Login{.seat = {3}, .name = "bob", .proof = bob},
                                     game::ListCharacters{.seat = {3}},
                                 });
        const Answered gone = ask(host, *one,
                                  {
                                      game::Leave{.seat = {3}},
                                      game::ListCharacters{.seat = {3}},
                                      game::Join{.seat = {3}, .character = {}, .name = "Dee"},
                                  });
        expect(sat.logged_in && sat.listed && sat.listed->size() == 1 && gone.listed &&
                   gone.listed->empty() && gone.refused == 1,
               "a seat that leaves before playing is logged out too");
        const sim::CharacterId who = joined.welcomes.front().character;
        static_cast<void>(
            ask(host, *one, {game::SetMode{.seat = {1}, .mode = sim::kFlying, .on = true}}));
        expect(host.get_simulation().get_character(who).modes == 0,
               "an account without permission cannot fly");
        // The host's own player also logs in, and is no admin either.
        const Answered own = ask(host, *host.get_link(),
                                 {
                                     game::Join{.seat = {1}, .character = {}, .name = "Cat"},
                                     game::Login{.seat = {1}, .name = "cat", .proof = {3}},
                                     game::Join{.seat = {1}, .character = {}, .name = "Cat"},
                                     game::SetMode{.seat = {1}, .mode = sim::kFlying, .on = true},
                                 });
        expect(own.refused == 1 && own.logged_in && own.welcomes.size() == 1 &&
                   host.get_simulation().get_character(own.welcomes.front().character).modes == 0,
               "a player on the host itself logs in too, and cannot fly without permission");
        host.run_tick();
    }
    std::optional<game::OpenedWorld> again = game::open_world(*map, setup);
    if (!again) {
        expect(false, "the world with accounts is opened again");
        return;
    }
    account::Account kept;
    const std::optional<std::string> bytes = again->state.store->get(account::make_key("ann"));
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    expect(value && record::read_value(*value, kept) && kept.characters == std::vector{anns} &&
               again->state.realm == realm,
           "the world keeps the account, its characters and the realm");
    hostcheck::make_admin(*again->state.store, "ann");
    session::Server host(game::create_host(std::move(again->level), std::move(again->state), map,
                                           check::get_scripts(), false));
    const std::shared_ptr<session::Link> link = host.connect();
    const account::Proof wrong = account::make_proof(realm, "ann", "not the password");
    const Answered denied =
        ask(host, *link, {game::Login{.seat = {1}, .name = "ann", .proof = wrong}});
    const Answered back = ask(
        host, *link,
        {game::Login{.seat = {1}, .name = "ann", .proof = ann}, game::ListCharacters{.seat = {1}}});
    expect(denied.denied == 1 && !denied.logged_in && back.logged_in && back.listed &&
               back.listed->size() == 1 && back.listed->front().number == anns &&
               back.logged_in->flags == std::vector<std::string>{"admin"},
           "logging in again needs the right password");
    const Answered joined =
        ask(host, *link, {game::Join{.seat = {1}, .character = anns, .name = {}}});
    if (joined.welcomes.empty()) {
        expect(false, "an account's player joins with the saved character");
        return;
    }
    const sim::CharacterId who = joined.welcomes.front().character;
    static_cast<void>(
        ask(host, *link, {game::SetMode{.seat = {1}, .mode = sim::kFlying, .on = true}}));
    expect(host.get_simulation().get_character(who).modes == sim::kFlying,
           "an account with permission can fly");
    // After two wrong proofs, every attempt on the account must wait a second,
    // from any connection.
    const std::shared_ptr<session::Link> guesser = host.connect();
    const std::shared_ptr<session::Link> owner = host.connect();
    const game::Login guess{.seat = {2}, .name = "ann", .proof = wrong};
    const game::Login right{.seat = {2}, .name = "ann", .proof = ann};
    const Answered twice = ask(host, *guesser, {guess, guess});
    const Answered third = ask(host, *guesser, {guess});
    const Answered early = ask(host, *owner, {right});
    for (int tick = 0; tick < 60; ++tick) {
        host.run_tick();
    }
    const Answered later = ask(host, *owner, {right});
    expect(twice.denied == 2 && twice.waits == 0 && third.waits == 1 && early.waits == 1 &&
               !early.logged_in && later.logged_in,
           "wrong passwords cause a wait for everyone who tries that account, and the right one "
           "works after it");
}

// The objects on the ground other than characters, each as "ID KIND ".
std::vector<std::string> describe_objects(const sim::Simulation& simulation) {
    std::vector<std::string> objects;
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        if (!object.owner && !sim::is_character(object.id)) {
            objects.push_back(std::format("{} {} ", object.id, object.kind));
        }
    }
    return objects;
}

// In the same form as describe_objects.
std::vector<std::string> describe_saved_objects(const store::Store& store) {
    std::vector<std::string> objects;
    store.scan("column/", [&](std::string_view, std::string_view bytes) {
        sim::ColumnContents column;
        const std::optional<record::Value> value = record::read_cbor(bytes);
        if (value && record::read_value(*value, column)) {
            for (const sim::Object& object : column.objects) {
                objects.push_back(std::format("{} {} ", object.id, object.kind));
            }
        }
        return true;
    });
    std::ranges::sort(objects);
    return objects;
}

// Changes a player's record: its character has fallen three times and holds a ball.
void keep_held(store::Store& store, sim::CharacterId holder) {
    const sim::Object ball = {
        .id = {std::uint64_t{1} << 62U},
        .kind = "ball",
        .owner = holder,
        .position = {},
        .values = {},
        .velocity = {},
    };
    const std::string name = std::format("player/{:010}", holder);
    const std::optional<std::string> bytes = store.get(name);
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    const record::Map* saved = value ? value->get_if<record::Map>() : nullptr;
    sim::CharacterObjects character;
    if (!value || saved == nullptr || !record::read_value(*value, character) ||
        character.character.id != holder || !character.held_objects.empty()) {
        expect(false, "a player who left has a record with their character, which holds nothing");
        return;
    }
    sim::set_value(character.character.values, "falls", 3.0);
    record::Map player = *saved;
    player.set("character", record::make_value(character.character));
    player.set("held_objects", record::make_value(std::vector<sim::Object>{ball}));
    store::Batch batch;
    batch.put(name, record::write_cbor(record::Value(std::move(player))));
    store.write(std::move(batch));
}

bool has_kept_falls(const sim::Simulation& simulation, sim::CharacterId who) {
    const sim::Value* falls = simulation.get_value(who, "falls");
    const double* number = falls != nullptr ? std::get_if<double>(falls) : nullptr;
    return number != nullptr && *number == 3.0;
}

// The world's objects are saved by column. A character and what it holds are
// saved with its player.
void check_reopened_world(const std::shared_ptr<const land::MapLand>& map,
                          const game::WorldSetup& setup, game::OpenedWorld again,
                          const std::vector<std::string>& left_objects,
                          const world::Position& left_at) {
    constexpr sim::CharacterId kHolder{2};
    keep_held(*again.state.store, kHolder);
    {
        session::Server host(game::create_host(std::move(again.level), std::move(again.state), map,
                                               check::get_scripts(), false));
        Follower follower(host);
        expect(host.get_simulation().get_objects().empty(),
               "the objects of an opened world stay out of the simulation until someone is near");
        const std::vector<game::CharacterInfo> kept = log_in(host, {1}, "ann")
                                                          ? request_characters(host, {1})
                                                          : std::vector<game::CharacterInfo>();
        expect(kept.size() == 3 && kept.at(0).name == "Ann" &&
                   kept.at(1).number == sim::CharacterId{2} && kept.at(2).name == "Cy O'Dell" &&
                   !kept.at(0).in_use && kept.at(1).seconds_played >= 6,
               "the account's characters are listed by name, and none is in use");
        const Heard back =
            send_request(host, game::Join{.seat = {1}, .character = kHolder, .name = {}});
        expect(back.welcomes.size() == 1 &&
                   measure_distance(
                       left_at,
                       host.get_simulation().get_character(back.welcomes.front().character).feet) <
                       0.5F,
               "a character comes back where it left");
        host.run_tick();
        host.run_tick();
        const std::vector<std::string> near = describe_objects(host.get_simulation());
        expect(host.get_simulation().get_held_objects(kHolder).size() == 1 &&
                   has_kept_falls(host.get_simulation(), kHolder) && !near.empty() &&
                   std::ranges::includes(left_objects, near),
               "the character is as it was and holds what it held, and the objects near it are "
               "there");
        expect(follower.is_in_step(host) && follower.ticks == 2,
               "the follower gets the objects that wake up, and matches the host");
        static_cast<void>(send_request(host, game::Leave{.seat = {1}}));
        host.run_tick();
        expect(host.get_simulation().get_objects().empty(),
               "when the character leaves, its objects go with it and the ones near it go to rest");
    }
    std::optional<game::OpenedWorld> once_more = game::open_world(*map, setup);
    if (!once_more) {
        expect(false, "the world is opened a third time");
        return;
    }
    const bool same = describe_saved_objects(*once_more->state.store) == left_objects;
    session::Server host(game::create_host(std::move(once_more->level), std::move(once_more->state),
                                           map, check::get_scripts(), false));
    const bool in = log_in(host, {1}, "ann") &&
                    send_request(host, game::Join{.seat = {1}, .character = kHolder, .name = {}})
                            .welcomes.size() == 1;
    expect(same && in && host.get_simulation().get_held_objects(kHolder).size() == 1 &&
               has_kept_falls(host.get_simulation(), kHolder),
           "a character is saved with what it holds, and other objects by their columns");
}

// A recipe comes from another machine, which could send anything.
void check_recipes() {
    const auto made = [](const game::Recipe& recipe) {
        return game::make_level(recipe, "", check::get_scripts()).has_value();
    };
    const auto world = [](std::int64_t east, std::int64_t block, std::int64_t levels) {
        game::Recipe recipe = game::make_world_recipe(true, game::kWorldStart, 4, 11);
        recipe.parameters.at(1) = east;
        recipe.parameters.at(3) = block;
        recipe.parameters.at(4) = levels;
        return recipe;
    };
    expect(made(game::make_generated_dungeon_recipe("hall", 3)) &&
               !made(game::make_generated_dungeon_recipe("palace", 3)) &&
               !made(game::make_trial_land_recipe(0)) &&
               !made(game::make_trial_land_recipe(100'000)),
           "an unknown kind of dungeon, or land of an unsupported size, is refused");
    expect(!made(world(0, 0, 11)) && !made(world(0, -4, 11)) && !made(world(0, 1'000'000, 11)) &&
               !made(world(0, 4, 0)) && !made(world(1'099'511'627'776, 4, 11)),
           "land with blocks of size zero, or with an impossible position, is refused");
}

void check_place_validation(const world::Land& land, const places::Placement& placed) {
    const auto refused = [&land](const places::Placement& placement) {
        try {
            static_cast<void>(places::make_place(*check::get_dungeons(), land, {1}, placement));
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    places::Placement wide = placed;
    wide.area.size.x = 1'000'000;
    places::Placement narrow = placed;
    narrow.area.size.z /= 2;
    places::Placement unknown = placed;
    unknown.plan = "palace";
    places::Placement far = placed;
    far.area.low.x = 2'000'000'000;
    expect(places::is_valid(placed) && !refused(placed) && refused(wide) && refused(narrow) &&
               refused(far) && refused(unknown),
           "a saved place is made again, and an impossible one is refused");
}

void check_world(const std::shared_ptr<const land::MapLand>& map, const std::filesystem::path& keep,
                 const char* map_path) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    world::Position left_at;
    std::vector<sim::ObjectId> placed;
    {
        std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
        expect(opened.has_value(), "a world is created where there is none");
        if (!opened) {
            return;
        }
        session::Server host(game::create_host(
            std::move(opened->level), std::move(opened->state), map, check::get_scripts(), false,
            game::make_world_recipe(true, game::kWorldStart, setup.block, setup.levels)));
        Follower early(host);
        Far far(host, {.delay = 2, .jitter = 1, .loss = 0.1F, .seed = 3},
                std::make_unique<session::MessageReader>(map_path));
        far.run_tick();
        static_cast<void>(receive_all(host));
        expect(send_request(host, game::Join{.seat = {1}, .character = {}, .name = "Ann"})
                           .refused.size() == 1 &&
                   log_in(host, {1}, "ann") && log_in(host, {2}, "ann"),
               "a player on the host itself logs in before joining");
        const Heard first =
            send_request(host, game::Join{.seat = {1}, .character = {}, .name = "Ann"});
        placed = first.places;
        expect(first.welcomes.size() == 1 && first.welcomes.front().number == sim::CharacterId{1} &&
                   first.welcomes.front().name == "Ann" && first.placed == 2,
               "the first player gets a new character with the requested name, and two places near "
               "it");
        const Heard second =
            send_request(host, game::Join{.seat = {2}, .character = {}, .name = "Bea"});
        expect(second.welcomes.size() == 1 &&
                   second.welcomes.front().number == sim::CharacterId{2} && second.placed == 0,
               "a second player gets a new character, and the same two places");
        if (first.welcomes.empty() || second.welcomes.empty()) {
            return;
        }
        const sim::CharacterId one = first.welcomes.front().character;
        const sim::CharacterId two = second.welcomes.front().character;
        const float beside = measure_distance(host.get_simulation().get_character(one).feet,
                                              host.get_simulation().get_character(two).feet);
        expect(beside > 0.7F && beside < 2.0F, "the second player starts beside the first");
        for (int tick = 0; tick < 300; ++tick) {
            host.get_link()->to_host.emplace_back(
                session::Input{.seat = {2}, .input = sim::make_push_input(0.0F, 1.0F), .tick = {}});
            far.run_tick();
            host.run_tick();
        }
        left_at = host.get_simulation().get_character(two).feet;
        Follower late(host, true);
        static_cast<void>(send_request(host, game::Leave{.seat = {2}}));
        const std::vector<game::CharacterInfo> all = request_characters(host, {1});
        expect(measure_distance(left_at, host.get_simulation().get_character(one).feet) > 20.0F &&
                   all.size() == 2 && all.at(0).in_use && !all.at(1).in_use &&
                   all.at(1).seconds_played == 5 && all.at(1).name == "Bea",
               "a player who left is listed as not playing, with the time played");
        expect(send_request(host,
                            game::Join{.seat = {2}, .character = sim::CharacterId{2}, .name = {}})
                       .refused.size() == 1,
               "the next player on that seat has to log in");
        const Heard back =
            log_in(host, {5}, "ann")
                ? send_request(
                      host, game::Join{.seat = {5}, .character = sim::CharacterId{2}, .name = {}})
                : Heard();
        expect(back.welcomes.size() == 1 && back.welcomes.front().number == sim::CharacterId{2} &&
                   back.welcomes.front().name == "Bea" &&
                   measure_distance(
                       left_at,
                       host.get_simulation().get_character(back.welcomes.front().character).feet) <
                       0.01F,
               "a player comes back with the same character in the same place, on any seat");
        const auto why = [&](const game::Join& join) {
            const Heard no = send_request(host, join);
            return no.refused.size() == 1 ? no.refused.front().reason : std::string("let in");
        };
        expect(
            log_in(host, {6}, "ann") &&
                why({.seat = {6}, .character = sim::CharacterId{1}, .name = {}}) ==
                    game::JoinRefused::kPlaying &&
                why({.seat = {6}, .character = sim::CharacterId{9}, .name = {}}).empty() &&
                why({.seat = {6}, .character = {}, .name = "ann"}) ==
                    game::JoinRefused::kNameTaken &&
                why({.seat = {6}, .character = {}, .name = "bEA"}) ==
                    game::JoinRefused::kNameTaken &&
                why({.seat = {6}, .character = {}, .name = "C3"}) == game::JoinRefused::kNoName &&
                why({.seat = {6}, .character = {}, .name = ""}) == game::JoinRefused::kNoName &&
                send_request(host, game::Join{.seat = {6}, .character = {}, .name = " Cy O'Dell "})
                        .welcomes.size() == 1,
            "a character in use, another account's character, a taken name and an invalid name are "
            "each refused with the right reason, and a new name is accepted");
        for (int tick = 0; tick < 60; ++tick) {
            far.run_tick();
            host.run_tick();
        }
        const session::PredictionStats ahead = far.ahead.get_stats();
        expect(ahead.mismatches == 0 && ahead.confirmed > timing::Tick{300} &&
                   ahead.predicted > ahead.confirmed && far.lag.get_traffic().unreadable == 0,
               "a distant client without a player follows a world while places are placed");
        expect(early.is_in_step(host) && late.is_in_step(host) && early.ticks == 360 &&
                   late.ticks == 60,
               "a simulation that follows a world matches the host");
    }
    std::optional<game::OpenedWorld> again = game::open_world(*map, setup);
    if (!again) {
        expect(false, "the world is opened again");
        return;
    }
    places::Places& kept_places = *again->state.places;
    const bool none_read = kept_places.get_places().empty();
    const places::KnownPlace* kept_first =
        placed.size() == 2 ? kept_places.find_or_load(placed.front()) : nullptr;
    expect(none_read && kept_first != nullptr &&
               kept_places.find_or_load(placed.back()) != nullptr &&
               kept_places.get_places().size() == 2,
           "no place is loaded when the world opens, and the saved ones are there when needed");
    if (kept_first == nullptr) {
        return;
    }
    check_place_validation(again->level.land.value_or(world::Land()), kept_first->placement);
    bool taken = false;
    expect(!game::open_world(*map, setup, &taken) && taken,
           "a world that is open cannot be opened by another host");
    const std::vector<std::string> left_objects = describe_saved_objects(*again->state.store);
    expect(std::ranges::all_of(placed,
                               [&](sim::ObjectId id) {
                                   return std::ranges::count(left_objects,
                                                             std::format("{} tower ", id)) == 1;
                               }),
           "a world saves the objects that bring its places, each once");
    check_reopened_world(map, setup, std::move(*again), left_objects, left_at);
}

void check_held_parts(const std::shared_ptr<const land::MapLand>& map) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = std::nullopt,
        .block = 4,
        .levels = 11,
    };
    std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
    if (!opened) {
        expect(false, "a world that is not saved is created");
        return;
    }
    const world::Position start = opened->level.start;
    // A portal near the start leads here.
    const world::Position far_east = world::add_offset(start, {3000.0F, 0.0F, 0.0F});
    opened->level.objects.push_back(world::make_portal_object({
        .position = world::add_offset(start, {8.0F, 0.0F, 0.0F}),
        .facing = {1.0F, 0.0F, 0.0F},
        .to = far_east,
        .turn = 0.0F,
    }));
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state), map,
                                           check::get_scripts(), false));
    // Two clients with one player each, and a third with a slow link whose
    // player stays at the start.
    Follower mine(host);
    Follower theirs(host.connect(true), true);
    Far far(host, {.delay = 2, .jitter = 1, .loss = 0.1F, .seed = 9});
    const Heard joined =
        send_request(host, game::Join{.seat = {1}, .character = {}, .name = "Ann"});
    theirs.link->to_host.emplace_back(game::Join{.seat = {1}, .character = {}, .name = "Bea"});
    host.run_tick();
    const std::vector<sim::CharacterId> both = host.get_simulation().get_characters();
    if (joined.welcomes.size() != 1 || both.size() != 2) {
        expect(false, "two clients each have a player join a world");
        return;
    }
    const sim::CharacterId one = joined.welcomes.front().character;
    const sim::CharacterId two = both.front() == one ? both.back() : both.front();
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = {1}, .character = {}, .name = "Cy"});
    const auto ticks = [&](int count, const sim::Input& input = {}) {
        for (int tick = 0; tick < count; ++tick) {
            host.get_link()->to_host.emplace_back(
                session::Input{.seat = {1}, .input = input, .tick = {}});
            far.run_tick();
            host.run_tick();
        }
    };
    const auto put = [&](const world::Position& feet) {
        theirs.link->to_host.emplace_back(game::MoveCharacter{.seat = {1}, .feet = feet});
        ticks(2);
    };
    ticks(30);
    expect(far.welcomes.size() == 1 && mine.is_in_step(host) && theirs.is_in_step(host) &&
               mine.has_character(two) && theirs.has_character(one) && theirs.has_all(host),
           "the clients of two players near each other both have the whole simulation");

    put(world::add_offset(start, {-3000.0F, 0.0F, 0.0F}));
    expect(mine.apply_messages(host) && theirs.apply_messages(host),
           "one of the two is moved far away");
    mine.asked_of.clear();
    theirs.asked_of.clear();
    const game::Look look{
        .eye = game::make_spot(world::add_offset(start, {0.0F, 3.0F, -5.0F})),
        .aim = game::make_spot(start),
        .extra_fov = 0,
        .behind_portal = false,
        .jumped = false,
    };
    static_cast<void>(send_request(host, session::LookUpdate{.seat = {1}, .look = look}));
    ticks(60, sim::make_push_input(0.0F, 1.0F));
    const bool apart_now =
        std::ranges::none_of(mine.replica->get_held_parts(), [&](game::PartId part) {
            return std::ranges::binary_search(theirs.replica->get_held_parts(), part);
        });
    expect(mine.apply_messages(host) && theirs.apply_messages(host) && apart_now &&
               !mine.replica->get_held_parts().empty() && !theirs.replica->get_held_parts().empty(),
           "when the players are far apart, each client has its own player's part and matches the "
           "host there");
    expect(mine.has_character(one) && !mine.has_character(two) && theirs.has_character(two) &&
               !theirs.has_character(one) && !mine.asked_of.contains(two) &&
               !theirs.asked_of.contains(one) && mine.looks_of.contains(one) &&
               !theirs.looks_of.contains(one),
           "each client is told nothing about the other's character or how its player looks");
    expect(!mine.has_all(host) && !theirs.has_all(host), "only the host has both parts");

    put(world::add_offset(host.get_simulation().get_character(one).feet, {300.0F, 0.0F, 0.0F}));
    ticks(10);
    expect(
        mine.is_in_step(host) && theirs.is_in_step(host) && mine.has_character(two) &&
            theirs.has_character(one) && theirs.looks_of.contains(one),
        "when the players are near again, each client has both parts and the other player's look");

    put(world::add_offset(far_east, {0.0F, 0.0F, 6.0F}));
    ticks(10);
    const world::Position before = host.get_simulation().get_character(one).feet;
    expect(mine.is_in_step(host) && theirs.apply_messages(host) && mine.has_character(two) &&
               measure_distance(before, host.get_simulation().get_character(two).feet) > 2000.0F,
           "a client also has what is on the far side of a portal near its player");
    const session::PredictionStats before_portal = far.ahead.get_stats();
    // The second player visits and goes back. Then the first walks through the
    // portal.
    put(world::add_offset(start, {4.0F, 0.0F, 3.0F}));
    put(world::add_offset(far_east, {0.0F, 0.0F, 6.0F}));
    expect(mine.is_in_step(host) && theirs.apply_messages(host),
           "a character that moves from one part to another is in the new part");
    static_cast<void>(send_request(host, game::MoveCharacter{
                                             .seat = {1},
                                             .feet = world::add_offset(start, {4.0F, 0.0F, 0.0F}),
                                         }));
    ticks(120, sim::make_push_input(1.0F, 0.0F));
    expect(host.get_simulation().count_travels(one) == 1 &&
               measure_distance(host.get_simulation().get_character(one).feet,
                                host.get_simulation().get_character(two).feet) < 100.0F,
           "the player goes in at one portal and comes out at the other");
    expect(mine.apply_messages(host) && theirs.apply_messages(host) && mine.has_character(two) &&
               theirs.has_character(one),
           "each client matches the host in its parts, before and after the portal");
    const session::PredictionStats ahead = far.ahead.get_stats();
    expect(ahead.mismatches == 0 && before_portal.mismatches == 0 &&
               ahead.confirmed > timing::Tick{200} && ahead.predicted > ahead.confirmed &&
               ahead.repeated_ticks > 0 && far.ahead.get_simulation() != nullptr &&
               far.ahead.get_simulation()->has_character(one) &&
               far.ahead.get_simulation()->has_character(two),
           "a distant client predicts correctly while it gains and loses parts");
}

int run(const char* map_path) {
    const physics::Runtime runtime;
    check_level();
    check_looks();
    check_recipes();
    hostcheck::check_scripts_sent();
    hostcheck::check_scripts_switched();
    hostcheck::check_waiting_for_scripts();
    check_resent_ticks();
    check_shared_level();
    check_used_once();
    check_flying();
    check_prediction_alone();
    check_prediction_together();
    check_camera_guesses();
    check_messages_as_bytes();
    check_transport();
    std::optional<land::Map> read = land::load_map(map_path);
    if (!read || !land::can_make_land(*read)) {
        std::println("FAILED: {} is not a map that can make land", map_path);
        return 1;
    }
    // Level, as in the game for now.
    const auto map = std::make_shared<const land::MapLand>(land::flatten(std::move(*read), 100));
    check::Folder keep("hostcheck");
    check_held_parts(map);
    check_world(map, keep.get_path(), map_path);
    keep.clear();
    check_unsaved_world(map, keep.get_path());
    keep.clear();
    hostcheck::check_planner(map);
    keep.clear();
    hostcheck::check_saving(map, keep.get_path());
    keep.clear();
    hostcheck::check_forgetting(map, keep.get_path());
    keep.clear();
    hostcheck::check_characters(map);
    hostcheck::check_tick_rate_changed(map, keep.get_path());
    keep.clear();
    hostcheck::check_commands(map, keep.get_path());
    keep.clear();
    hostcheck::check_places(map, keep.get_path());
    keep.clear();
    hostcheck::check_place_range(map);
    check_accounts(map, keep.get_path());
    return check::print_summary("ersatsz-hostcheck");
}

} // namespace

int main(int argc, char** argv) {
    return check::run_checks([&] {
        if (argc != 2) {
            std::println(stderr, "usage: ersatsz-hostcheck MAP");
            return 2;
        }
        assets::use_game("checks/small_game");
        return run(argv[1]);
    });
}
