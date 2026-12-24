#include "crash_checks.h"

#include "far.h"

#include "common/check.h"
#include "game/host.h"
#include "game/messages.h"
#include "session/server.h"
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
    const auto store = store::Store::open(copy);
    return store ? (*store)->get("player/0000000001") : std::nullopt;
}

} // namespace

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

} // namespace hostcheck
