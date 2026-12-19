#include "host/replica.h"

#include "host/host.h"

#include <utility>
#include <variant>

namespace host {

Replica::Replica(world::Dungeon level) : level_(std::move(level)) {
    // As the host makes its own: see Host::Host.
    const sim::Ground ground =
        level_.land && level_.land->levels >= 2 ? land_ground_of(*level_.land) : sim::Ground();
    simulation_ = std::make_unique<sim::Simulation>(level_.pieces, ground, level_.portals,
                                                    level_.locks, placed_near(places_));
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
        told_.erase(next);
        any = true;
    }
    if (any) {
        simulation_->placed();
    }
    return true;
}

bool Replica::began(const Began& began) {
    begun_ = site_up_to(began.sites) && simulation_->restore(began.snapshot);
    return begun_;
}

bool Replica::ticked(const Ticked& ticked) {
    if (!begun_ || ticked.tick != simulation_->tick() + 1) {
        return false;
    }
    for (const Change& change : ticked.changes) {
        if (const Added* added = std::get_if<Added>(&change)) {
            simulation_->add(added->character, added->spawn, added->keys);
        } else if (const Removed* removed = std::get_if<Removed>(&change)) {
            simulation_->remove(removed->character);
        } else if (const Carried* carried = std::get_if<Carried>(&change)) {
            simulation_->carry(carried->taken, carried->opened);
        } else if (const Sited* sited = std::get_if<Sited>(&change);
                   sited != nullptr && !site_up_to(sited->site)) {
            return false;
        }
    }
    simulation_->step(ticked.inputs, ticked.rules);
    return simulation_->hash() == ticked.hash;
}

} // namespace host
