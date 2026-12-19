#include "remote/replica.h"

#include "host/host.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace remote {

Replica::Replica(world::Dungeon level) : level_(std::move(level)) {
    // As the host makes its own: see Host::Host.
    const sim::Ground ground = level_.land && level_.land->levels >= 2
                                   ? host::land_ground_of(*level_.land)
                                   : sim::Ground();
    simulation_ = std::make_unique<sim::Simulation>(level_.pieces, ground, level_.portals,
                                                    level_.locks, host::placed_near(places_));
}

void Replica::placed(const world::PlacedSite& site) {
    told_.emplace(site.number, site.placement);
}

bool Replica::site_up_to(std::uint32_t number) {
    bool any = false;
    while (places_.sites().size() < number) {
        const auto next = told_.find(static_cast<std::uint32_t>(places_.sites().size()) + 1);
        if (next == told_.end()) {
            return false;
        }
        // Made here as the host made it: a site is the same wherever it is
        // made from how it was placed.
        const world::PlacedSite& site = places_.add(next->second);
        if (level_.land) {
            level_.land->holes.push_back(site.hole);
        }
        any = true;
    }
    if (any) {
        simulation_->placed();
    }
    return true;
}

bool Replica::began(const host::Began& began) {
    begun_ = site_up_to(began.sites) && simulation_->restore(began.snapshot);
    return begun_;
}

bool Replica::ready_for(const host::Ticked& ticked) const {
    return begun_ && ticked.tick == simulation_->tick() + 1 &&
           std::ranges::all_of(ticked.changes, [&](const host::Change& change) {
               const host::Sited* sited = std::get_if<host::Sited>(&change);
               return sited == nullptr || sited->site <= places_.sites().size() ||
                      told_.contains(sited->site);
           });
}

bool Replica::change(const host::Change& change) {
    if (const host::Added* added = std::get_if<host::Added>(&change)) {
        simulation_->add(added->character, added->spawn, added->keys);
    } else if (const host::Removed* removed = std::get_if<host::Removed>(&change)) {
        simulation_->remove(removed->character);
    } else if (const host::Carried* carried = std::get_if<host::Carried>(&change)) {
        simulation_->carry(carried->taken, carried->opened);
    } else if (const host::Moded* moded = std::get_if<host::Moded>(&change)) {
        if (!simulation_->has(moded->character)) {
            return false;
        }
        simulation_->mode(moded->character, moded->modes);
    } else if (const host::Sited* sited = std::get_if<host::Sited>(&change)) {
        return site_up_to(sited->site);
    }
    return true;
}

void Replica::step(const sim::Inputs& inputs, const sim::Rules& rules) {
    simulation_->step(inputs, rules);
}

bool Replica::ticked(const host::Ticked& ticked) {
    if (!ready_for(ticked)) {
        return false;
    }
    bool good = true;
    for (const host::Change& each : ticked.changes) {
        good = change(each) && good;
    }
    step(ticked.inputs, ticked.rules);
    return good && simulation_->hash() == ticked.hash;
}

bool Replica::match(const Replica& other) {
    begun_ = other.begun_ && site_up_to(static_cast<std::uint32_t>(other.places_.sites().size())) &&
             simulation_->restore(other.simulation_->save());
    return begun_;
}

} // namespace remote
