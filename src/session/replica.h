#pragma once

#include "session/link.h"

#include <memory>
#include <vector>

namespace session {

// A client's simulation, changed only by what the host sends.
class Replica {
public:
    explicit Replica(std::unique_ptr<game::FollowerWorld> world);

    // Returns false if a change cannot be applied.
    [[nodiscard]] bool start(const FollowStarted& message);
    [[nodiscard]] bool is_started() const {
        return started_;
    }

    // Call for every message from the host, in case a later tick needs it.
    void prepare(const HostMessage& message);

    // Only the next tick can be, and only once it has what it needs.
    [[nodiscard]] bool can_apply(const TickUpdate& update) const;

    // Returns false if the result differs from the host's, which is always a
    // bug.
    [[nodiscard]] bool apply_tick(const TickUpdate& update);

    // These two are for predicting ticks.
    [[nodiscard]] bool apply_change(const game::Change& change);
    void step(const game::Inputs& inputs, const game::Rules& rules);

    [[nodiscard]] bool copy_from(const Replica& other);

    [[nodiscard]] const game::Simulation& get_simulation() const {
        return world_->get_simulation();
    }
    [[nodiscard]] const game::FollowerWorld& get_world() const {
        return *world_;
    }

    [[nodiscard]] const std::vector<game::PartId>& get_held_parts() const {
        return held_parts_;
    }
    // Of the last tick applied. The inputs may include characters that have left.
    [[nodiscard]] const game::Inputs& get_inputs() const {
        return inputs_;
    }
    [[nodiscard]] const game::Rules& get_rules() const {
        return rules_;
    }
    // Of the held parts, as the host sends it with each tick.
    [[nodiscard]] std::uint64_t hash() const;

private:
    std::unique_ptr<game::FollowerWorld> world_;
    bool started_ = false;
    // Lowest first.
    std::vector<game::PartId> held_parts_;
    game::Inputs inputs_;
    game::Rules rules_;
};

} // namespace session
