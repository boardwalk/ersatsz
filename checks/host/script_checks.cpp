#include "script_checks.h"

#include "common/check.h"
#include "common/scripts.h"
#include "far.h"
#include "game/commands.h"
#include "game/host.h"
#include "game/level.h"
#include "game/messages.h"
#include "game/seam.h"
#include "record/variant.h"
#include "session/lag.h"
#include "session/link.h"
#include "session/replica.h"
#include "session/server.h"
#include "session/wire.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace hostcheck {

using check::expect;

// The host has a script that a client does not have in its own files.
void check_scripts_sent() {
    script::Scripts scripts = *check::get_scripts();
    scripts["kinds/shared/only_here"] = "return 1";
    const auto all = std::make_shared<const script::Scripts>(scripts);
    const game::Recipe recipe = game::make_generated_dungeon_recipe("hall", 1);
    std::optional<world::Level> made = game::make_level(recipe, {}, all);
    if (!made) {
        expect(false, "a dungeon is generated, to send scripts with");
        return;
    }
    session::Server host(game::create_host(std::move(*made), std::nullopt, all, false, recipe));
    const std::shared_ptr<session::Link> link = host.connect();
    const std::string bytes = session::encode_message(link->to_client.front());
    session::MessageReader reader("");
    const std::optional<session::HostMessage> back = reader.decode(bytes);
    const auto* world = back ? std::get_if<game::WorldInfo>(&*back) : nullptr;
    scripts.erase("planner");
    expect(world != nullptr && *world->scripts == scripts,
           "a client is sent all scripts of the host, except the planner");
    expect(!reader.decode(bytes), "a client refuses a second world");
}

namespace {

// The same scripts, but characters run at half the speed.
script::SharedScripts make_slower_scripts() {
    constexpr std::string_view kSpeed = "RUN_SPEED = 6";
    script::Scripts scripts = *check::get_scripts();
    std::string& character = scripts.at("kinds/character");
    const std::size_t at = character.find(kSpeed);
    expect(at != std::string::npos, "the character of the checks has a speed to change");
    if (at != std::string::npos) {
        character.replace(at, kSpeed.size(), "RUN_SPEED = 3");
    }
    return std::make_shared<const script::Scripts>(std::move(scripts));
}

// Gets a host with a dungeon, which finds `found` when it is told to reload.
std::unique_ptr<session::Server> create_switching_host(script::SharedScripts found) {
    const game::Recipe recipe = game::make_generated_dungeon_recipe("hall", 1);
    std::optional<world::Level> made = game::make_level(recipe, {}, check::get_scripts());
    if (!made) {
        return nullptr;
    }
    return std::make_unique<session::Server>(
        game::create_host(std::move(*made), std::nullopt, check::get_scripts(), false, recipe,
                          [found = std::move(found)] { return found; }));
}

// This host has no accounts, so everyone may send commands.
void send_reload(session::Link& link) {
    link.to_host.emplace_back(game::Command{
        .seat = {1},
        .number = 1,
        .value = record::make_variant_value(game::AdminCommand(game::ReloadScripts())),
    });
}

} // namespace

// The scripts change while a character runs, and one client joins between the news of it
// and the change.
void check_scripts_switched() {
    const std::unique_ptr<session::Server> host = create_switching_host(make_slower_scripts());
    if (!host) {
        expect(false, "a dungeon is generated, to change scripts in");
        return;
    }
    const auto make_far = [&](std::uint64_t seed) {
        return std::make_unique<Far>(
            *host, session::LagOptions{.delay = 3, .jitter = 1, .loss = 0.1F, .seed = seed},
            std::make_unique<session::MessageReader>(""));
    };
    const std::unique_ptr<Far> far = make_far(5);
    far->lag.get_link()->to_host.emplace_back(
        game::Join{.seat = {1}, .character = std::nullopt, .name = {}});
    std::unique_ptr<Far> late;
    timing::Tick switched_at;
    for (int tick = 0; tick < 260; ++tick) {
        if (tick == 60) {
            send_reload(*host->get_link());
        }
        if (tick == 90) {
            late = make_far(6);
        }
        if (late) {
            late->run_tick();
        }
        far->run_both(*host, {{{1}, walk_square(tick, 25)}});
        if (switched_at == timing::Tick{} &&
            host->get_simulation().get_kinds()->version == script::Version{1}) {
            switched_at = host->get_simulation().get_tick();
        }
    }
    expect(switched_at == timing::Tick{120},
           "a host uses new scripts a second after it is told to");
    for (const Far* each : {far.get(), late.get()}) {
        const session::PredictionStats stats = each->ahead.get_stats();
        expect(stats.mismatches == 0 && stats.confirmed > timing::Tick{200} &&
                   each->ahead.get_simulation()->get_kinds()->version == script::Version{1},
               "clients change to the host's new scripts at the same tick as the host");
    }
}

void check_waiting_for_scripts() {
    const std::unique_ptr<session::Server> host = create_switching_host(make_slower_scripts());
    if (!host) {
        return;
    }
    const std::shared_ptr<session::Link> link = host->connect();
    link->to_host.emplace_back(session::Follow{});
    send_reload(*link);
    std::unique_ptr<session::Replica> replica;
    std::optional<session::HostMessage> coming;
    bool has_waited = false;
    bool good = true;
    for (int tick = 0; tick < 130; ++tick) {
        host->run_tick();
        for (; !link->to_client.empty(); link->to_client.pop_front()) {
            const session::HostMessage& each = link->to_client.front();
            if (std::unique_ptr<game::FollowerWorld> world = game::create_follower_world(each)) {
                replica = std::make_unique<session::Replica>(std::move(world));
            } else if (const auto* started = std::get_if<session::FollowStarted>(&each)) {
                good = replica->start(*started) && good;
            } else if (std::holds_alternative<game::ScriptsComing>(each)) {
                coming = each;
            } else if (const session::TickUpdate* update = session::find_update(each)) {
                if (coming && !replica->can_apply(*update)) {
                    has_waited = true;
                    replica->prepare(*std::exchange(coming, std::nullopt));
                }
                good = replica->apply_tick(*update) && good;
            }
        }
    }
    expect(good && has_waited,
           "a client that lacks the new scripts waits with the change until it has them");
}

} // namespace hostcheck
