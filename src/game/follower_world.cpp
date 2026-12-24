#include "game/follower_world.h"

#include <algorithm>
#include <exception>
#include <utility>
#include <variant>

namespace game {

sim::PlacedSource make_site_lookup(const places::PlacedSites& places) {
    return [&places](world::Cell low, world::Cell high) {
        const places::NearbyParts near = places.find_parts_in_area(low, high);
        sim::PlacedPieces placed;
        for (const places::PlacedSite::Group* group : near.groups) {
            placed.groups.push_back({.id = group->id, .pieces = group->pieces});
        }
        placed.portals = near.portals;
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

FollowerWorld::FollowerWorld(world::Level level, sim::Kinds kinds) : level_(std::move(level)) {
    const sim::GroundSource ground = level_.land && level_.land->levels >= 2
                                         ? make_land_ground(*level_.land)
                                         : sim::GroundSource();
    simulation_ = std::make_unique<Simulation>(level_.pieces, ground, level_.portals,
                                               make_site_lookup(placed_sites_), std::move(kinds));
    // The host sends what a column contains as it wakes, and the ids it may
    // use.
    simulation_->set_storage(sim::get_empty_storage());
    simulation_->use_granted_ids();
}

void FollowerWorld::update_sites() {
    if (level_.land) {
        level_.land->holes.clear();
        for (const auto& [number, placed] : placed_sites_.get_sites()) {
            level_.land->holes.push_back(placed.hole);
        }
    }
    simulation_->reload_ground();
}

bool FollowerWorld::put_site(const SiteAdded& sited) {
    // Skip sites that are already the same.
    if (const places::PlacedSite* existing = placed_sites_.find(sited.number);
        existing != nullptr && existing->placement == sited.placement) {
        return true;
    }
    try {
        // A site's number and placement always give the same site.
        static_cast<void>(placed_sites_.put(sited.number, sited.placement));
    } catch (const std::exception&) {
        // This build cannot make the dungeon.
        return false;
    }
    update_sites();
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
    } else if (const auto* placed = std::get_if<ObjectPlaced>(&change)) {
        simulation_->put_object(placed->object, placed->at);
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
    } else if (const auto* site = std::get_if<SiteAdded>(&change)) {
        return put_site(*site);
    } else if (const auto* removed_site = std::get_if<SiteRemoved>(&change);
               removed_site != nullptr && placed_sites_.remove(removed_site->number)) {
        update_sites();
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
        const places::PlacedSite* existing = placed_sites_.find(number);
        if (existing != nullptr && existing->placement == each.placement) {
            continue;
        }
        try {
            static_cast<void>(placed_sites_.put(number, each.placement));
        } catch (const std::exception&) {
            return false;
        }
        changed = true;
    }
    if (changed) {
        update_sites();
    }
    return simulation_->restore(other.simulation_->save());
}

} // namespace game
