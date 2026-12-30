#include "game/follower_world.h"

#include "logging/logging.h"
#include "sim/scripts.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace game {

namespace {

const logging::Tag kLog("game.scripts");

sim::PlacedSource make_place_lookup(const places::Places* places) {
    if (places == nullptr) {
        return {};
    }
    return [places](world::Cell low, world::Cell high) {
        sim::PlacedPieces placed;
        for (const places::Place::Group* group : places->find_groups_in_area(low, high)) {
            placed.groups.push_back({.id = group->id, .pieces = group->pieces});
        }
        return placed;
    };
}

} // namespace

sim::GroundSource make_land_ground(const world::Land& land) {
    return [&land](world::Cell chunk) {
        return sim::ChunkGround{
            .pieces = land::make_ground_pieces(land, chunk.x, chunk.z, world::kChunkCells,
                                               world::kChunkCells),
            .faces = land::make_ground_faces(land, chunk.x, chunk.z, world::kChunkCells,
                                             world::kChunkCells),
        };
    };
}

std::unique_ptr<Simulation> make_simulation(const world::Level& level, const places::Places* places,
                                            sim::Kinds kinds) {
    return std::make_unique<Simulation>(
        level.pieces,
        level.land && level.land->levels >= 2 ? make_land_ground(*level.land) : sim::GroundSource(),
        make_place_lookup(places), std::move(kinds));
}

void cut_land(world::Level& level, const std::map<sim::ObjectId, places::KnownPlace>& places) {
    if (!level.land) {
        return;
    }
    level.land->holes.clear();
    for (const auto& [id, place] : places) {
        if (place.made) {
            level.land->holes.append_range(place.made->outside.holes);
        }
    }
}

FollowerWorld::FollowerWorld(const WorldInfo& world)
    : level_(world.level), place_maker_(world.places) {
    simulation_ =
        make_simulation(level_, &places_, sim::load_kinds(world.scripts, world.scripts_version));
    // The host sends what a column contains as it wakes, and the ids it may
    // use.
    simulation_->set_storage(sim::get_empty_storage());
    simulation_->use_granted_ids();
}

void FollowerWorld::update_places(const std::vector<world::Area>& changed) {
    cut_land(level_, places_.get_places());
    simulation_->reload_ground(changed);
}

bool FollowerWorld::apply(const PlaceAdded& sited) {
    // Skip places that are already the same.
    std::vector<world::Area> changed{sited.placement.area};
    if (const places::KnownPlace* existing = places_.find(sited.id)) {
        if (existing->placement == sited.placement) {
            return true;
        }
        changed.push_back(existing->placement.area);
    }
    const std::shared_ptr<const places::Place> made =
        place_maker_.finish(simulation_->get_kinds()->version, sited.id, sited.placement);
    if (!made) {
        return false;
    }
    places_.put(made);
    update_places(changed);
    return true;
}

void FollowerWorld::add_scripts(script::Version version, const script::SharedScripts& scripts) {
    coming_kinds_[version] = std::make_shared<sim::Kinds>(sim::load_kinds(scripts, version));
    // The places are made again with them, in time for the switch.
    place_maker_.get_places().add_scripts(version, scripts);
    for (const auto& [id, place] : places_.get_places()) {
        place_maker_.start(version, id, place.placement);
    }
}

bool FollowerWorld::has_scripts_for(const Change& change) const {
    const auto* switched = std::get_if<ScriptsSwitched>(&change);
    return switched == nullptr || switched->version == simulation_->get_kinds()->version ||
           coming_kinds_.contains(switched->version);
}

bool FollowerWorld::replace_scripts(script::Version version) {
    if (version == simulation_->get_kinds()->version) {
        return true;
    }
    const auto coming = coming_kinds_.find(version);
    if (coming == coming_kinds_.end()) {
        return false;
    }
    simulation_->use_kinds(coming->second);
    logging::log_info(kLog, "now using version {} of the host's scripts", version);
    coming_kinds_.erase(coming_kinds_.begin(), coming_kinds_.upper_bound(version));
    place_maker_.get_places().forget_old_scripts(version);
    std::vector<std::pair<sim::ObjectId, places::Placement>> known;
    for (const auto& [id, place] : places_.get_places()) {
        known.emplace_back(id, place.placement);
    }
    std::vector<world::Area> changed;
    for (const auto& [id, placement] : known) {
        if (const auto made = place_maker_.finish(version, id, placement)) {
            places_.put(made);
        } else {
            static_cast<void>(places_.remove(id));
        }
        changed.push_back(placement.area);
    }
    if (!known.empty()) {
        update_places(changed);
    }
    return true;
}

bool FollowerWorld::apply_change(const Change& change) {
    return std::visit([this](const auto& each) { return this->apply(each); }, change);
}

bool FollowerWorld::apply(const CharacterAdded& change) {
    const sim::ObjectId id = change.added.character.id;
    if (!sim::is_character(id) || simulation_->has_character(id)) {
        return false;
    }
    simulation_->add_character(change.added);
    return true;
}

bool FollowerWorld::apply(const CharacterRemoved& change) {
    if (!simulation_->has_character(change.character)) {
        return false;
    }
    // The host keeps the character and what it holds.
    static_cast<void>(simulation_->remove_character(change.character));
    return true;
}

bool FollowerWorld::apply(const ContentsAdded& change) {
    simulation_->load_column({
        .column = change.column,
        .values = change.values,
        .objects = change.objects,
    });
    return true;
}

bool FollowerWorld::apply(const PartitionMessage& change) {
    simulation_->send_to_partition(change.at, change.name, change.values);
    return true;
}

bool FollowerWorld::apply(const RequestMade& change) {
    static_cast<void>(simulation_->send_request(change.character, change.name, change.values));
    return true;
}

bool FollowerWorld::apply(const PlaceComing& change) {
    place_maker_.start(simulation_->get_kinds()->version, change.id, change.placement);
    return true;
}

bool FollowerWorld::apply(const PlaceRemoved& change) {
    place_maker_.cancel(change.id);
    const places::KnownPlace* existing = places_.find(change.id);
    const world::Area area = existing != nullptr ? existing->placement.area : world::Area();
    if (places_.remove(change.id)) {
        update_places({area});
    }
    return true;
}

bool FollowerWorld::apply(const ModesSet& change) {
    if (!simulation_->has_character(change.character)) {
        return false;
    }
    simulation_->set_modes(change.character, change.modes);
    return true;
}

bool FollowerWorld::apply(const IdsGranted& change) {
    simulation_->grant_ids(change.column, change.range);
    return true;
}

bool FollowerWorld::apply(const ScriptsSwitched& change) {
    return replace_scripts(change.version);
}

bool FollowerWorld::apply(const ClockSet& change) {
    simulation_->set_clock({
        .tick_rate = timing::TickRate(change.ticks_per_second),
        .tick = change.tick,
        .time = change.time,
    });
    return true;
}

void FollowerWorld::step(const Inputs& inputs) {
    simulation_->step(inputs);
}

void FollowerWorld::reset_to_tick(timing::Tick tick) {
    static_cast<void>(simulation_->restore({.tick = tick, .objects = {}, .characters = {}}));
}

void FollowerWorld::put_part(Part part) {
    simulation_->restore_column(std::move(part));
}

void FollowerWorld::drop_part(PartId part) {
    simulation_->drop_column(part);
}

void FollowerWorld::keep_only(const std::vector<PartId>& parts) {
    for (const PartId each : simulation_->get_occupied_columns()) {
        if (!std::ranges::binary_search(parts, each)) {
            simulation_->drop_column(each);
        }
    }
}

bool FollowerWorld::copy_from(const FollowerWorld& other) {
    // Usually the places are the same already, and nothing is rebuilt.
    std::vector<sim::ObjectId> removed;
    std::vector<world::Area> changed;
    for (const auto& [id, each] : places_.get_places()) {
        if (other.places_.find(id) == nullptr) {
            removed.push_back(id);
            changed.push_back(each.placement.area);
        }
    }
    for (const sim::ObjectId id : removed) {
        static_cast<void>(places_.remove(id));
    }
    for (const auto& [id, each] : other.places_.get_places()) {
        const places::KnownPlace* existing = places_.find(id);
        if (existing == nullptr || existing->made != each.made) {
            if (existing != nullptr) {
                changed.push_back(existing->placement.area);
            }
            places_.put(each.made);
            changed.push_back(each.placement.area);
        }
    }
    if (!changed.empty()) {
        update_places(changed);
    }
    simulation_->use_kinds(other.simulation_->get_kinds());
    simulation_->set_clock(other.simulation_->get_clock());
    return simulation_->restore(other.simulation_->save());
}

} // namespace game
