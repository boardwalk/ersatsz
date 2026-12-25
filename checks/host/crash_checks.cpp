#include "crash_checks.h"

#include "far.h"

#include "common/check.h"
#include "game/host.h"
#include "game/messages.h"
#include "game/world_time.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "session/server.h"
#include "sim/ids.h"
#include "sim/object.h"
#include "store/store.h"

#include <algorithm>
#include <chrono>
#include <cmath>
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
    const auto store = store::Store::open(copy);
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
    session::Server host(
        game::create_host(std::move(opened->level), std::move(opened->state), map, false));
    join(host);
    for (std::uint64_t tick = 0; tick + 60 < game::kSaveTicks; ++tick) {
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
    constexpr std::uint64_t kPlayed = 90;
    constexpr std::uint64_t kHour = std::uint64_t{3600} * sim::kTicksPerSecond;
    {
        std::optional<game::OpenedWorld> opened = open();
        if (!opened) {
            expect(false, "a world is made to close for a while");
            return;
        }
        session::Server host(
            game::create_host(std::move(opened->level), std::move(opened->state), map, false));
        for (std::uint64_t tick = 0; tick < kPlayed; ++tick) {
            host.run_tick();
        }
    }
    std::uint64_t closed_at = 0;
    {
        // Pretend that it was closed an hour ago.
        const auto store = store::Store::open(keep / "world");
        const std::optional<std::string> bytes = store ? (*store)->get("world/time") : std::nullopt;
        const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
        game::SavedTime time;
        if (!value || !record::read_value(*value, time)) {
            expect(false, "a world saves its time");
            return;
        }
        closed_at = time.tick;
        time.saved_at -= 3600;
        store::Batch batch;
        batch.put("world/time", record::write_cbor(record::make_value(time)));
        (*store)->write(std::move(batch));
    }
    std::optional<game::OpenedWorld> again = open();
    if (!again) {
        expect(false, "a closed world opens again");
        return;
    }
    session::Server host(
        game::create_host(std::move(again->level), std::move(again->state), map, false));
    const std::uint64_t now = host.get_simulation().get_tick();
    expect(closed_at == kPlayed && now >= closed_at + kHour && now < closed_at + (2 * kHour),
           "the time of a world goes on while it is closed");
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
               stats.predicted > stats.confirmed,
           "a distant client follows a world that has been closed");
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
    session::Server host(
        game::create_host(std::move(opened->level), std::move(opened->state), map, false));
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
    expect(!ask("drop", {{"object", 5.0}}) && !ask("hurt", {}) && !ask("use", {}),
           "a host ignores invalid requests");
}

void check_death_far_away(const std::shared_ptr<const land::MapLand>& map) {
    std::optional<game::OpenedWorld> opened =
        game::open_world(*map, {.start = {}, .save_folder = {}, .block = 4, .levels = 11});
    if (!opened) {
        expect(false, "a world is made to die in");
        return;
    }
    const world::Position away = world::add_offset(opened->level.start, {3000.0F, 0.0F, 0.0F});
    sim::ObjectsState objects;
    objects.next_id = sim::IdAllocator::kFirstId + sim::IdAllocator::kBlockSize;
    // Enough baddies around it to kill it quickly.
    constexpr std::uint64_t kBaddies = 5;
    for (std::uint64_t index = 0; index < kBaddies; ++index) {
        const float angle = 1.25F * static_cast<float>(index);
        const world::Vec3 beside(1.4F * std::cos(angle), 0.0F, 1.4F * std::sin(angle));
        objects.objects.push_back({
            .id = sim::IdAllocator::kFirstId + index,
            .kind = "baddie",
            .owner = 0,
            .position = world::normalize(world::add_offset(away, beside)),
            .values = {{"walks", true}},
            .velocity = {},
        });
    }
    opened->state.objects = std::move(objects);
    session::Server host(
        game::create_host(std::move(opened->level), std::move(opened->state), map, false));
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
    float furthest = 0.0F;
    for (int tick = 0; tick < 300; ++tick) {
        ticks(1);
        furthest = std::max(furthest, measure_distance(start, simulation.get_character(who).feet));
    }
    expect(furthest > 2900.0F && simulation.count_travels(who) == 1 &&
               measure_distance(start, simulation.get_character(who).feet) < 1.0F,
           "a character that dies far away goes back to where it started");
    const sim::Simulation* ahead = far.ahead.get_simulation();
    expect(far.ahead.get_stats().mismatches == 0 && ahead != nullptr && ahead->has_character(who) &&
               ahead->count_travels(who) == 1 &&
               measure_distance(start, ahead->get_character(who).feet) < 1.0F,
           "its distant client follows it there");
}

} // namespace

void check_characters(const std::shared_ptr<const land::MapLand>& map) {
    check_invalid_requests(map);
    check_death_far_away(map);
}

} // namespace hostcheck
