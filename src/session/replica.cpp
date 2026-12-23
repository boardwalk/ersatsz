#include "session/replica.h"

#include <algorithm>
#include <utility>

namespace session {

Replica::Replica(std::unique_ptr<game::FollowerWorld> world) : world_(std::move(world)) {}

bool Replica::began(const Began& began) {
    bool good = true;
    for (const game::Change& each : began.before) {
        good = world_->apply_change(each) && good;
    }
    world_->reset_to_tick(began.tick);
    for (const game::Part& each : began.parts) {
        world_->put_part(each);
    }
    holds_ = began.holds;
    std::ranges::sort(holds_);
    begun_ = good;
    return begun_;
}

bool Replica::ready_for(const Ticked& ticked) const {
    return begun_ && ticked.tick == world_->get_simulation().tick() + 1;
}

bool Replica::change(const game::Change& change) {
    return world_->apply_change(change);
}

void Replica::step(const game::Inputs& inputs, const game::Rules& rules) {
    world_->step(inputs, rules);
}

bool Replica::ticked(const Ticked& ticked) {
    if (!ready_for(ticked)) {
        return false;
    }
    // In the order the host did it: see Ticked.
    const auto holds = [this](game::PartId part) {
        const auto at = std::ranges::lower_bound(holds_, part);
        if (at == holds_.end() || *at != part) {
            holds_.insert(at, part);
        }
    };
    for (const game::PartId each : ticked.leaving) {
        std::erase(holds_, each);
        world_->drop_part(each);
    }
    bool good = true;
    for (const game::Change& each : ticked.changes) {
        good = change(each) && good;
    }
    for (const game::Part& each : ticked.given) {
        holds(each.objects.column);
        world_->put_part(each);
    }
    for (const game::PartId each : ticked.coming) {
        holds(each);
    }
    // Whatever is in a part it does not hold is not its to keep.
    world_->keep_only(holds_);
    for (const game::Change& each : ticked.begins) {
        good = change(each) && good;
    }
    step(ticked.inputs, ticked.rules);
    for (const game::Part& each : ticked.after) {
        world_->put_part(each);
    }
    return good && world_->get_simulation().hash(holds_) == ticked.hash;
}

bool Replica::match(const Replica& other) {
    begun_ = other.begun_ && world_->copy_from(*other.world_);
    holds_ = other.holds_;
    return begun_;
}

} // namespace session
