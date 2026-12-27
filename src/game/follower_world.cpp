#include "game/follower_world.h"

#include "logging/logging.h"
#include "sim/scripts.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace game {

namespace {

const logging::Tag kLog("game.scripts");

} // namespace

sim::PlacedSource make_site_lookup(const places::PlacedSites& places) {
    return [&places](world::Cell low, world::Cell high) {
        sim::PlacedPieces placed;
        for (const places::PlacedSite::Group* group : places.find_groups_in_area(low, high)) {
            placed.groups.push_back({.id = group->id, .pieces = group->pieces});
        }
        return placed;
    };
}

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

FollowerWorld::FollowerWorld(world::Level level, const script::SharedScripts& scripts,
                             std::uint32_t scripts_version)
    : level_(std::move(level)), site_maker_(std::make_shared<const dungeon::Generator>(scripts)) {
    const sim::GroundSource ground = level_.land && level_.land->levels >= 2
                                         ? make_land_ground(*level_.land)
                                         : sim::GroundSource();
    simulation_ =
        std::make_unique<Simulation>(level_.pieces, ground, make_site_lookup(placed_sites_),
                                     sim::load_kinds(scripts, scripts_version));
    // The host sends what a column contains as it wakes, and the ids it may
    // use.
    simulation_->set_storage(sim::get_empty_storage());
    simulation_->use_granted_ids();
}

void FollowerWorld::update_sites() {
    if (level_.land) {
        level_.land->holes.clear();
        for (const auto& [number, placed] : placed_sites_.get_sites()) {
            level_.land->holes.push_back(placed.made->hole);
        }
    }
    simulation_->reload_ground();
}

bool FollowerWorld::put_site(const SiteAdded& sited) {
    // Skip sites that are already the same.
    if (const places::KnownSite* existing = placed_sites_.find(sited.number);
        existing != nullptr && existing->placement == sited.placement) {
        return true;
    }
    const std::shared_ptr<const places::PlacedSite> made =
        site_maker_.finish(sited.number, sited.placement);
    if (!made) {
        return false;
    }
    placed_sites_.put(made);
    update_sites();
    return true;
}

void FollowerWorld::add_scripts(std::uint32_t version, const script::SharedScripts& scripts) {
    coming_kinds_[version] = std::make_shared<sim::Kinds>(sim::load_kinds(scripts, version));
}

bool FollowerWorld::has_scripts_for(const Change& change) const {
    const auto* switched = std::get_if<ScriptsSwitched>(&change);
    return switched == nullptr || switched->version == simulation_->get_kinds()->version ||
           coming_kinds_.contains(switched->version);
}

bool FollowerWorld::replace_scripts(std::uint32_t version) {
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
    return true;
}

bool FollowerWorld::apply_change(const Change& change) {
    if (const auto* added = std::get_if<CharacterAdded>(&change)) {
        const sim::CharacterId id = added->added.character.id;
        if (!sim::is_character(id) || simulation_->has_character(id)) {
            return false;
        }
        simulation_->add_character(added->added);
    } else if (const auto* removed = std::get_if<CharacterRemoved>(&change)) {
        if (!simulation_->has_character(removed->character)) {
            return false;
        }
        // The host keeps the character and what it holds.
        static_cast<void>(simulation_->remove_character(removed->character));
    } else if (const auto* woken = std::get_if<ColumnWoken>(&change)) {
        simulation_->load_column(
            {.column = woken->column, .values = woken->values, .objects = woken->objects});
    } else if (const auto* message = std::get_if<PartitionMessage>(&change)) {
        simulation_->send_to_partition(message->at, message->name, message->values);
    } else if (const auto* request = std::get_if<RequestMade>(&change)) {
        static_cast<void>(
            simulation_->send_request(request->character, request->name, request->values));
    } else if (const auto* modes = std::get_if<ModesSet>(&change)) {
        if (!simulation_->has_character(modes->character)) {
            return false;
        }
        simulation_->set_modes(modes->character, modes->modes);
    } else if (const auto* ids = std::get_if<IdsGranted>(&change)) {
        simulation_->grant_ids(ids->column, ids->range);
    } else if (const auto* switched = std::get_if<ScriptsSwitched>(&change)) {
        return replace_scripts(switched->version);
    } else if (const auto* clock = std::get_if<ClockSet>(&change)) {
        simulation_->set_clock({
            .tick_rate = timing::TickRate(clock->ticks_per_second),
            .tick = clock->tick,
            .time = clock->time,
        });
    } else if (const auto* site = std::get_if<SiteAdded>(&change)) {
        return put_site(*site);
    } else if (const auto* coming = std::get_if<SiteComing>(&change)) {
        site_maker_.start(coming->number, coming->placement);
    } else if (const auto* removed_site = std::get_if<SiteRemoved>(&change)) {
        site_maker_.cancel(removed_site->number);
        if (placed_sites_.remove(removed_site->number)) {
            update_sites();
        }
    }
    return true;
}

void FollowerWorld::step(const Inputs& inputs, const Rules& rules) {
    simulation_->step(inputs, rules);
}

void FollowerWorld::reset_to_tick(std::uint64_t tick) {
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
    // Usually the sites are the same already, and nothing is rebuilt.
    std::vector<std::uint32_t> removed;
    for (const auto& [number, each] : placed_sites_.get_sites()) {
        if (other.placed_sites_.find(number) == nullptr) {
            removed.push_back(number);
        }
    }
    bool changed = !removed.empty();
    for (const std::uint32_t number : removed) {
        static_cast<void>(placed_sites_.remove(number));
    }
    for (const auto& [number, each] : other.placed_sites_.get_sites()) {
        const places::KnownSite* existing = placed_sites_.find(number);
        if (existing == nullptr || existing->made != each.made) {
            placed_sites_.put(each.made);
            changed = true;
        }
    }
    if (changed) {
        update_sites();
    }
    simulation_->use_kinds(other.simulation_->get_kinds());
    simulation_->set_clock(other.simulation_->get_clock());
    return simulation_->restore(other.simulation_->save());
}

} // namespace game
