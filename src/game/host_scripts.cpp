// The part of the host that changes to other scripts while the world runs.

#include "game/host.h"
#include "logging/logging.h"
#include "sim/scripts.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace game {

namespace {

const logging::Tag kLog("game.scripts");

} // namespace

// Clients never run the planner, so they are not sent it.
script::SharedScripts Host::choose_client_scripts(script::Scripts scripts) {
    scripts.erase(std::string(Planner::kScript));
    return std::make_shared<const script::Scripts>(std::move(scripts));
}

void Host::check_coming_scripts() {
    if (coming_scripts_ && coming_scripts_->due <= simulation_->get_world_time()) {
        ComingScripts due = *std::move(coming_scripts_);
        coming_scripts_.reset();
        replace_scripts(std::move(due));
    }
}

// Loads them at once, so that a mistake in one ends the program before anyone else has
// them. The switch is a second later, so that clients have them by then.
script::Version Host::prepare_scripts(script::Scripts scripts) {
    const auto all = std::make_shared<const script::Scripts>(std::move(scripts));
    const script::Version version = get_scripts_version().get_next();
    shared_places_->add_scripts(version, all);
    ComingScripts coming{
        .scripts = all,
        .client_scripts = choose_client_scripts(*all),
        .kinds = std::make_shared<sim::Kinds>(sim::load_kinds(all, version)),
        .planner = planner_ ? std::make_unique<Planner>(*planner_world_, all,
                                                        shared_places_->find_dungeons(version))
                            : nullptr,
        .due = simulation_->get_world_time() + kSecondsOfNotice,
    };
    // The places are made again with the new scripts, in time for the switch.
    for (const auto& [id, place] : get_places()) {
        if (place.made || place.failed_with) {
            place_maker_.start(version, id, place.placement);
        }
    }
    logging::log_info(kLog, "read {} new scripts, version {}", all->size(), version);
    coming_scripts_ = std::move(coming);
    for (const auto& [client, places] : client_places_) {
        send_coming_scripts(client);
    }
    return version;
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
    const script::Version version = coming.kinds->version;
    simulation_->use_kinds(std::move(coming.kinds));
    planner_ = std::move(coming.planner);
    dungeons_ = shared_places_->find_dungeons(version);
    shared_places_->forget_old_scripts(version);
    seen_distances_.clear();
    raise_places_version(std::nullopt);
    report_change(ScriptsSwitched{.version = version}, std::nullopt);
    // Each place whose ground is not what it was puts itself right (check_made_place).
    // Those that the old scripts could not make are tried again.
    std::vector<std::pair<sim::ObjectId, places::Placement>> made;
    for (const auto& [id, place] : get_places()) {
        if (place.made || place.failed_with) {
            made.emplace_back(id, place.placement);
        }
    }
    std::vector<world::Area> changed;
    for (const auto& [id, placement] : made) {
        static_cast<void>(make_place(id, placement));
        changed.push_back(placement.area);
    }
    if (!made.empty()) {
        update_ground(changed);
    }
    logging::log_info(kLog, "now using version {} of the scripts", version);
}

} // namespace game
