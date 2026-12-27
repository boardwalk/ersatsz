#include "crash_checks.h"
#include "common/scripts.h"

#include "far.h"
#include "older_world.h"

#include "common/check.h"
#include "game/host.h"
#include "game/messages.h"
#include "session/server.h"
#include "sim/ids.h"
#include "sim/object.h"
#include "store/store.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace hostcheck {

using check::expect;

namespace {

// Joins on seat 1 of the host's own client, which follows the simulation.
void join(session::Server& host) {
    host.get_link()->to_host.emplace_back(
        game::Login{.seat = 1, .name = "ann", .proof = {1, 2, 3}});
    host.get_link()->to_host.emplace_back(session::Follow{});
    host.get_link()->to_host.emplace_back(game::Join{.seat = 1, .character = {}, .name = "Ann"});
    host.run_tick();
}

// Reads the first player from a copy of the world, which is what a crash would
// leave.
std::optional<std::string> read_saved_player(const std::filesystem::path& keep) {
    const std::filesystem::path copy = keep / "copy";
    std::filesystem::remove_all(copy);
    std::filesystem::copy(keep / "world", copy, std::filesystem::copy_options::recursive);
    const auto store = store::Store::open_to_write(copy);
    return store ? (*store)->get("player/0000000001") : std::nullopt;
}

void check_saving_while_playing(const std::shared_ptr<const land::MapLand>& map,
                                const std::filesystem::path& keep) {
    std::optional<game::OpenedWorld> opened =
        game::open_world(*map, {.start = {}, .save_folder = keep, .block = 4, .levels = 11});
    if (!opened) {
        expect(false, "a world is made to save");
        return;
    }
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state), map,
                                           check::get_scripts(), false));
    join(host);
    const std::uint64_t save_at = timing::TickRate().convert_to_ticks(game::kSaveSeconds);
    for (std::uint64_t tick = 0; tick + 60 < save_at; ++tick) {
        host.run_tick();
    }
    const std::optional<std::string> before = read_saved_player(keep);
    for (int tick = 0; tick < 60; ++tick) {
        host.run_tick();
    }
    // Another thread writes it.
    std::optional<std::string> after = read_saved_player(keep);
    for (int wait = 0; wait < 100 && (!after || after == before); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        after = read_saved_player(keep);
    }
    expect(before.has_value() && after.has_value() && before != after,
           "a host saves its players each minute, while they play");
}

void check_world_time(const std::shared_ptr<const land::MapLand>& map,
                      const std::filesystem::path& keep) {
    const auto open = [&] {
        return game::open_world(*map, {.start = {}, .save_folder = keep, .block = 4, .levels = 11});
    };
    constexpr std::uint64_t kPlayed = 90; // ticks
    constexpr double kHour = 3600.0;
    constexpr timing::TickRate kOtherRate(30);
    {
        std::optional<game::OpenedWorld> opened = open();
        if (!opened) {
            expect(false, "a world is made to close for a while");
            return;
        }
        session::Server host(game::create_host(std::move(opened->level), std::move(opened->state),
                                               map, check::get_scripts(), false));
        for (std::uint64_t tick = 0; tick < kPlayed; ++tick) {
            host.run_tick();
        }
    }
    const std::optional<double> closed_at = make_world_older(keep, 3600);
    if (!closed_at) {
        expect(false, "a world saves its time");
        return;
    }
    std::optional<game::OpenedWorld> again = open();
    if (!again) {
        expect(false, "a closed world opens again");
        return;
    }
    session::Server host(game::create_host(std::move(again->level), std::move(again->state), map,
                                           check::get_scripts(), false, game::Recipe(),
                                           kOtherRate));
    const std::uint64_t now = host.get_simulation().get_tick();
    const double time = host.get_simulation().get_world_time();
    expect(*closed_at == 1.5 && time >= *closed_at + kHour && time < *closed_at + (2 * kHour),
           "the time of a world goes on while it is closed, also with another tick rate");
    // A distant client starts with a tick this high.
    Far far(host, {.delay = 3, .jitter = 1, .loss = 0.05F, .seed = 4});
    far.lag.get_link()->to_host.emplace_back(
        game::Login{.seat = 1, .name = "ann", .proof = {1, 2, 3}});
    far.lag.get_link()->to_host.emplace_back(game::Join{.seat = 1, .character = {}, .name = "Ann"});
    for (int tick = 0; tick < 120; ++tick) {
        far.run_both(host);
    }
    const session::PredictionStats stats = far.ahead.get_stats();
    expect(far.welcomes.size() == 1 && stats.mismatches == 0 && stats.confirmed > now &&
               stats.predicted > stats.confirmed &&
               far.ahead.get_simulation()->get_tick_rate() == kOtherRate,
           "a distant client follows a world that has been closed, with the host's tick rate");
}

} // namespace

void check_saving(const std::shared_ptr<const land::MapLand>& map,
                  const std::filesystem::path& keep) {
    check_saving_while_playing(map, keep / "playing");
    check_world_time(map, keep / "closed");
}

namespace {

void check_invalid_requests(const std::shared_ptr<const land::MapLand>& map) {
    std::optional<game::OpenedWorld> opened =
        game::open_world(*map, {.start = {}, .save_folder = {}, .block = 4, .levels = 11});
    if (!opened) {
        expect(false, "a world is made to send requests in");
        return;
    }
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state), map,
                                           check::get_scripts(), false));
    join(host);
    const auto ask = [&](std::string name, sim::Values values) {
        host.get_link()->to_client.clear();
        host.get_link()->to_host.emplace_back(
            game::AskCharacter{.seat = 1, .name = std::move(name), .values = std::move(values)});
        host.run_tick();
        // True if the clients are told of it.
        return std::ranges::any_of(host.get_link()->to_client, [](const auto& message) {
            const auto* update = std::get_if<session::TickUpdate>(&message);
            return update != nullptr &&
                   std::ranges::any_of(update->changes, [](const game::Change& change) {
                       return std::holds_alternative<game::RequestMade>(change);
                   });
        });
    };
    const sim::Value object = sim::ObjectRef{.id = 987654321};
    expect(ask("drop", {{"object", object}}), "a host passes on a valid request");
    expect(!ask("drop", {{"object", 5.0}}) && !ask("drop", {}) && !ask("shout", {}),
           "a host ignores invalid requests");
}

void check_coming_from_far_away(const std::shared_ptr<const land::MapLand>& map) {
    std::optional<game::OpenedWorld> opened =
        game::open_world(*map, {.start = {}, .save_folder = {}, .block = 4, .levels = 11});
    if (!opened) {
        expect(false, "a world is made to go far away in");
        return;
    }
    const world::Position away = world::add_offset(opened->level.start, {3000.0F, 0.0F, 0.0F});
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state), map,
                                           check::get_scripts(), false));
    Far far(host, {.delay = 3, .jitter = 1, .loss = 0.05F, .seed = 4});
    far.lag.get_link()->to_host.emplace_back(game::Join{.seat = 1, .character = {}, .name = "Ann"});
    const auto ticks = [&](int count) {
        for (int tick = 0; tick < count; ++tick) {
            far.run_both(host);
        }
    };
    ticks(60);
    if (far.welcomes.size() != 1) {
        expect(false, "a distant player joins a world");
        return;
    }
    const sim::CharacterId who = far.welcomes.front().character;
    const sim::Simulation& simulation = host.get_simulation();
    const world::Position start = far.welcomes.front().feet;
    far.lag.get_link()->to_host.emplace_back(game::MoveCharacter{.seat = 1, .feet = away});
    ticks(60);
    const float furthest = measure_distance(start, simulation.get_character(who).feet);
    // `fly_down` takes the small game's character back.
    far.run_both(host, {{1, sim::make_input({"fly_down"})}});
    for (int tick = 0; tick < 60; ++tick) {
        far.run_both(host, {{1, sim::Input{}}});
    }
    expect(furthest > 2900.0F && simulation.count_travels(who) == 1 &&
               measure_distance(start, simulation.get_character(who).feet) < 1.0F,
           "a character can travel back from far away");
    const sim::Simulation* ahead = far.ahead.get_simulation();
    expect(far.ahead.get_stats().mismatches == 0 && ahead != nullptr && ahead->has_character(who) &&
               ahead->count_travels(who) == 1 &&
               measure_distance(start, ahead->get_character(who).feet) < 1.0F,
           "its distant client follows it there");
}

} // namespace

void check_characters(const std::shared_ptr<const land::MapLand>& map) {
    check_invalid_requests(map);
    check_coming_from_far_away(map);
}

} // namespace hostcheck
