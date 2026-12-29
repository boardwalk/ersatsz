#include "session/replica.h"

#include <algorithm>
#include <utility>

namespace session {

Replica::Replica(std::unique_ptr<game::FollowerWorld> world) : world_(std::move(world)) {}

bool Replica::start(const FollowStarted& message) {
    bool succeeded = true;
    for (const game::Change& each : message.changes) {
        succeeded = world_->apply_change(each) && succeeded;
    }
    world_->reset_to_tick(message.tick);
    for (const game::Part& each : message.parts) {
        world_->put_part(each);
    }
    held_parts_ = message.held_parts;
    std::ranges::sort(held_parts_);
    inputs_.clear();
    rules_ = {};
    started_ = succeeded;
    return started_;
}

void Replica::prepare(const HostMessage& message) {
    game::prepare_follower_world(*world_, message);
}

bool Replica::can_apply(const TickUpdate& update) const {
    return started_ && update.tick == world_->get_simulation().get_tick() + 1 &&
           std::ranges::all_of(update.changes, [this](const game::Change& each) {
               return world_->has_scripts_for(each);
           });
}

bool Replica::apply_change(const game::Change& change) {
    return world_->apply_change(change);
}

void Replica::step(const game::Inputs& inputs, const game::Rules& rules) {
    world_->step(inputs, rules);
}

bool Replica::apply_tick(const TickUpdate& update) {
    if (!can_apply(update)) {
        return false;
    }
    const auto add_held_part = [this](game::PartId part) {
        const auto at = std::ranges::lower_bound(held_parts_, part);
        if (at == held_parts_.end() || *at != part) {
            held_parts_.insert(at, part);
        }
    };
    for (const game::PartId each : update.dropped_parts) {
        std::erase(held_parts_, each);
        world_->drop_part(each);
    }
    bool succeeded = true;
    for (const game::Change& each : update.changes) {
        succeeded = apply_change(each) && succeeded;
    }
    for (const game::Part& each : update.full_parts) {
        add_held_part(each.objects.column);
        world_->put_part(each);
    }
    for (const game::PartId each : update.empty_parts) {
        add_held_part(each);
    }
    // Ticks can move characters into parts that are not held.
    world_->keep_only(held_parts_);
    for (const game::Change& each : update.start_changes) {
        succeeded = apply_change(each) && succeeded;
    }
    // The host only sends what differs from the tick before.
    for (const auto& [character, input] : update.inputs) {
        inputs_.insert_or_assign(character, input);
    }
    rules_ = update.rules.value_or(rules_);
    step(inputs_, rules_);
    for (const game::Part& each : update.full_parts_after) {
        world_->put_part(each);
    }
    return succeeded && hash() == update.hash;
}

std::uint32_t Replica::hash() const {
    return convert_hash(world_->get_simulation().hash(held_parts_));
}

bool Replica::copy_from(const Replica& other) {
    started_ = other.started_ && world_->copy_from(*other.world_);
    held_parts_ = other.held_parts_;
    inputs_ = other.inputs_;
    rules_ = other.rules_;
    return started_;
}

} // namespace session
