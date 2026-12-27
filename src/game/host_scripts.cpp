// The part of the host that changes to other scripts while the world runs.

#include "game/host.h"
#include "logging/logging.h"
#include "sim/scripts.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace game {

namespace {

const logging::Tag kLog("game.scripts");

script::Scripts get_dungeon_scripts(script::Scripts scripts) {
    std::erase_if(scripts, [](const auto& each) { return !each.first.starts_with("dungeon/"); });
    return scripts;
}

// The sites in the world were made with the dungeon scripts that the host began with, and
// clients that join later must make the same ones.
void keep_dungeon_scripts(script::Scripts& scripts, const script::Scripts& old) {
    script::Scripts kept = get_dungeon_scripts(old);
    if (get_dungeon_scripts(scripts) == kept) {
        return;
    }
    logging::log_warning(kLog, "the scripts of dungeons have changed too, which needs a restart; "
                               "until then, the old ones are used");
    std::erase_if(scripts, [](const auto& each) { return each.first.starts_with("dungeon/"); });
    scripts.merge(kept);
}

} // namespace

// Clients never run the planner, so they are not sent it.
script::SharedScripts Host::choose_client_scripts(script::Scripts scripts) {
    scripts.erase(std::string(Planner::kScript));
    return std::make_shared<const script::Scripts>(std::move(scripts));
}

void Host::check_for_scripts() {
    const std::uint64_t tick = simulation_->get_tick();
    if (coming_scripts_) {
        if (coming_scripts_->due <= tick) {
            ComingScripts due = *std::move(coming_scripts_);
            coming_scripts_.reset();
            replace_scripts(std::move(due));
        }
        return;
    }
    if (!script_source_ || tick % simulation_->get_tick_rate().get_per_second() != 0) {
        return;
    }
    if (const script::SharedScripts found = script_source_()) {
        prepare_scripts(*found);
    }
}

// Loads them at once, so that a mistake in one ends the program before anyone else has
// them. The switch is a second later, so that clients have them by then.
void Host::prepare_scripts(script::Scripts scripts) {
    keep_dungeon_scripts(scripts, *scripts_);
    const auto all = std::make_shared<const script::Scripts>(std::move(scripts));
    const timing::TickRate tick_rate = simulation_->get_tick_rate();
    ComingScripts coming{
        .scripts = all,
        .client_scripts = choose_client_scripts(*all),
        .kinds = std::make_shared<sim::Kinds>(
            sim::load_kinds(all, simulation_->get_kinds()->version + 1)),
        .planner = planner_ ? std::make_unique<Planner>(*planner_world_, all, dungeons_, tick_rate)
                            : nullptr,
        .due = simulation_->get_tick() + tick_rate.get_per_second(),
    };
    logging::log_info(kLog, "read {} new scripts, version {}, for tick {}", all->size(),
                      coming.kinds->version, coming.due);
    coming_scripts_ = std::move(coming);
    for (const auto& [client, sites] : client_sites_) {
        send_coming_scripts(client);
    }
}

void Host::send_coming_scripts(session::ClientId client) {
    if (coming_scripts_) {
        server_->send(client, ScriptsComing{
                                  .version = coming_scripts_->kinds->version,
                                  .scripts = coming_scripts_->client_scripts,
                              });
    }
}

void Host::replace_scripts(ComingScripts coming) {
    scripts_ = std::move(coming.scripts);
    client_scripts_ = std::move(coming.client_scripts);
    const std::uint32_t version = coming.kinds->version;
    simulation_->use_kinds(std::move(coming.kinds));
    planner_ = std::move(coming.planner);
    report_change(ScriptsSwitched{.version = version}, std::nullopt);
    logging::log_info(kLog, "now using version {} of the scripts", version);
}

} // namespace game
