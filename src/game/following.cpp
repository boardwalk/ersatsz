#include "game/following.h"

#include "game/locks.h"

#include <algorithm>
#include <exception>
#include <utility>
#include <variant>

namespace game {

sim::Nearby placed_near(const places::Places& places) {
    return [&places](world::Cell low, world::Cell high) {
        const places::PlacedNear near = places.near(low, high);
        sim::Placed placed;
        for (const places::PlacedSite::Group* group : near.groups) {
            placed.groups.push_back({.id = group->id, .pieces = group->pieces});
        }
        placed.portals = near.portals;
        return placed;
    };
}

sim::Ground land_ground_of(const world::Land& land) {
    return [&land](world::Cell chunk) {
        return sim::ChunkGround{
            .pieces =
                land::land_ground(land, chunk.x, chunk.z, world::kChunkCells, world::kChunkCells),
            .faces =
                land::land_faces(land, chunk.x, chunk.z, world::kChunkCells, world::kChunkCells),
        };
    };
}

Following::Following(world::Level level, sim::Kinds kinds) : level_(std::move(level)) {
    // As the host makes its own.
    const sim::Ground ground =
        level_.land && level_.land->levels >= 2 ? land_ground_of(*level_.land) : sim::Ground();
    simulation_ = std::make_unique<Simulation>(level_.pieces, ground, level_.portals,
                                               placed_near(places_), std::move(kinds));
    // What is over a column at rest is the host's to keep: it is given
    // here as the column wakes. And the ids a column gives are the host's
    // to hand out.
    simulation_->kept_by(sim::nobody());
    simulation_->given_ids();
}

// The land has a hole over each site there is.
void Following::placed() {
    if (level_.land) {
        level_.land->holes.clear();
        for (const auto& [number, site] : places_.sites()) {
            level_.land->holes.push_back(site.hole);
        }
    }
    simulation_->placed();
}

bool Following::site(const Sited& sited) {
    // One that is there already, placed the same, is not made again.
    if (const places::PlacedSite* here = places_.find(sited.number);
        here != nullptr && here->placement == sited.placement) {
        return true;
    }
    try {
        // Made here as the host made it: a site is the same wherever it
        // is made from its number and how it is placed.
        static_cast<void>(places_.put(sited.number, sited.placement));
    } catch (const std::exception&) {
        // Its dungeon cannot be made in it: not a site this build places.
        return false;
    }
    placed();
    return true;
}

bool Following::change(const Change& change) {
    if (const auto* added = std::get_if<Added>(&change)) {
        if (simulation_->has(added->character)) {
            return false;
        }
        simulation_->add(added->character, added->spawn, added->holding);
    } else if (const auto* removed = std::get_if<Removed>(&change)) {
        if (!simulation_->has(removed->character)) {
            return false;
        }
        // It is gone from here with all it holds, which the host keeps if
        // it is to come back.
        static_cast<void>(simulation_->remove(removed->character));
    } else if (const auto* woke = std::get_if<Woke>(&change)) {
        simulation_->wake(
            {.column = woke->column, .carrying = woke->carrying, .things = woke->things});
    } else if (const auto* laid = std::get_if<Laid>(&change)) {
        simulation_->lay(laid->thing, laid->at);
    } else if (const auto* heard = std::get_if<Heard>(&change)) {
        simulation_->tell(heard->at, heard->what, heard->with);
    } else if (const auto* moded = std::get_if<Moded>(&change)) {
        if (!simulation_->has(moded->character)) {
            return false;
        }
        simulation_->mode(moded->character, moded->modes);
    } else if (const auto* granted = std::get_if<Granted>(&change)) {
        simulation_->grant(granted->column, granted->range);
    } else if (const auto* sited = std::get_if<Sited>(&change)) {
        return site(*sited);
    } else if (const auto* unsited = std::get_if<Unsited>(&change);
               unsited != nullptr && places_.remove(unsited->number)) {
        placed();
    }
    return true;
}

void Following::step(const Inputs& inputs, const Rules& rules) {
    simulation_->step(inputs, rules);
}

void Following::begin(std::uint64_t tick) {
    static_cast<void>(simulation_->restore({.tick = tick, .things = {}, .characters = {}}));
}

void Following::put(Part part) {
    simulation_->put(std::move(part));
}

void Following::drop(Where part) {
    simulation_->drop(part);
}

void Following::hold_only(const std::vector<Where>& parts) {
    for (const Where each : simulation_->occupied()) {
        if (!std::ranges::binary_search(parts, each)) {
            simulation_->drop(each);
        }
    }
}

bool Following::match(const Following& other) {
    // The sites the other has, as it has them, and no others. Mostly they
    // are the same already, and nothing is made or gathered again.
    std::vector<std::uint32_t> gone;
    for (const auto& [number, each] : places_.sites()) {
        if (other.places_.find(number) == nullptr) {
            gone.push_back(number);
        }
    }
    bool changed = !gone.empty();
    for (const std::uint32_t number : gone) {
        static_cast<void>(places_.remove(number));
    }
    for (const auto& [number, each] : other.places_.sites()) {
        const places::PlacedSite* here = places_.find(number);
        if (here != nullptr && here->placement == each.placement) {
            continue;
        }
        try {
            static_cast<void>(places_.put(number, each.placement));
        } catch (const std::exception&) {
            return false;
        }
        changed = true;
    }
    if (changed) {
        placed();
    }
    return simulation_->restore(other.simulation_->save());
}

} // namespace game
