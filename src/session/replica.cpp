#include "session/replica.h"

#include <utility>

namespace session {

Replica::Replica(std::unique_ptr<game::Following> world) : world_(std::move(world)) {}

bool Replica::began(const Began& began) {
    bool good = true;
    for (const game::Change& each : began.before) {
        good = world_->change(each) && good;
    }
    begun_ = good && world_->restore(began.snapshot);
    return begun_;
}

bool Replica::ready_for(const Ticked& ticked) const {
    return begun_ && ticked.tick == world_->simulation().tick() + 1;
}

bool Replica::change(const game::Change& change) {
    return world_->change(change);
}

void Replica::step(const game::Inputs& inputs, const game::Rules& rules) {
    world_->step(inputs, rules);
}

bool Replica::ticked(const Ticked& ticked) {
    if (!ready_for(ticked)) {
        return false;
    }
    bool good = true;
    for (const game::Change& each : ticked.changes) {
        good = change(each) && good;
    }
    step(ticked.inputs, ticked.rules);
    return good && world_->simulation().hash() == ticked.hash;
}

bool Replica::match(const Replica& other) {
    begun_ = other.begun_ && world_->match(*other.world_);
    return begun_;
}

} // namespace session
