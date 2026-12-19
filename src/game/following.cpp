#include "game/following.h"

#include <exception>
#include <utility>
#include <variant>

namespace game {

sim::Nearby placed_near(const world::Places& places) {
    return [&places](world::Cell low, world::Cell high) {
        const world::PlacedNear near = places.near(low, high);
        sim::Placed placed;
        for (const world::PlacedSite::Group* group : near.groups) {
            placed.groups.push_back({.id = group->id, .pieces = group->pieces});
        }
        placed.portals = near.portals;
        placed.locks = near.locks;
        return placed;
    };
}

sim::Ground land_ground_of(const world::Land& land) {
    return [&land](world::Cell chunk) {
        return sim::ChunkGround{
            .pieces =
                world::land_ground(land, chunk.x, chunk.z, world::kChunkCells, world::kChunkCells),
            .faces =
                world::land_faces(land, chunk.x, chunk.z, world::kChunkCells, world::kChunkCells),
        };
    };
}

Following::Following(world::Dungeon level) : level_(std::move(level)) {
    // As the host makes its own.
    const sim::Ground ground =
        level_.land && level_.land->levels >= 2 ? land_ground_of(*level_.land) : sim::Ground();
    simulation_ = std::make_unique<Simulation>(level_.pieces, ground, level_.portals, level_.locks,
                                               placed_near(places_));
}

bool Following::site(const Sited& sited) {
    if (sited.number <= places_.sites().size()) {
        return true;
    }
    if (sited.number != places_.sites().size() + 1) {
        return false;
    }
    try {
        // Made here as the host made it: a site is the same wherever it
        // is made from how it was placed.
        const world::PlacedSite& made = places_.add(sited.placement);
        if (level_.land) {
            level_.land->holes.push_back(made.hole);
        }
    } catch (const std::exception&) {
        // Its dungeon cannot be made in it: not a site this build places.
        return false;
    }
    simulation_->placed();
    return true;
}

bool Following::change(const Change& change) {
    if (const auto* added = std::get_if<Added>(&change)) {
        simulation_->add(added->character, added->spawn, added->keys);
    } else if (const auto* removed = std::get_if<Removed>(&change)) {
        simulation_->remove(removed->character);
    } else if (const auto* carried = std::get_if<Carried>(&change)) {
        simulation_->carry(carried->taken, carried->opened);
    } else if (const auto* moded = std::get_if<Moded>(&change)) {
        if (!simulation_->has(moded->character)) {
            return false;
        }
        simulation_->mode(moded->character, moded->modes);
    } else if (const auto* sited = std::get_if<Sited>(&change)) {
        return site(*sited);
    }
    return true;
}

void Following::step(const Inputs& inputs, const Rules& rules) {
    simulation_->step(inputs, rules);
}

bool Following::restore(const Snapshot& snapshot) {
    return simulation_->restore(snapshot);
}

bool Following::match(const Following& other) {
    for (const world::PlacedSite& each : other.places_.sites()) {
        if (!site({.number = each.number, .placement = each.placement})) {
            return false;
        }
    }
    return simulation_->restore(other.simulation_->save());
}

} // namespace game
