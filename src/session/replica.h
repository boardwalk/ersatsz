#pragma once

#include "session/link.h"

#include <memory>
#include <vector>

// What a client has of a host that is somewhere else: nothing of the
// host's own, only what it is told over a link (session/link.h).
namespace session {

// A simulation kept in step with a host's by what the host tells a client
// that follows it (Follow), and by nothing else. It has the game's world
// as one that follows begins with it (game::FollowerWorld); it is begun from
// how the host's simulation stood (FollowStarted), and then given each tick
// (TickUpdate). After each it stands as the host's did after that tick.
//
// What is done between ticks, what is asked in one and what a snapshot
// holds are the game's, handed on unopened.
class Replica {
public:
    explicit Replica(std::unique_ptr<game::FollowerWorld> world);

    // Begins as the host's simulation stood. False if that cannot be done.
    [[nodiscard]] bool began(const FollowStarted& began);
    [[nodiscard]] bool begun() const {
        return begun_;
    }

    // Whether a tick can be taken yet: it is the one after the last.
    [[nodiscard]] bool ready_for(const TickUpdate& ticked) const;

    // One tick, as the host took it. False if the simulation does not come
    // out as the host's did, which nothing but a fault brings about: the
    // tick could not be taken yet, or the two have come apart.
    [[nodiscard]] bool ticked(const TickUpdate& ticked);

    // The parts of a tick, for a simulation that looks ahead of the host:
    // one thing done between ticks, which is false if it cannot be done;
    // and one tick taken with what is asked.
    [[nodiscard]] bool change(const game::Change& change);
    void step(const game::Inputs& inputs, const game::Rules& rules);

    // Makes this stand as another does. False if that cannot be done.
    [[nodiscard]] bool match(const Replica& other);

    [[nodiscard]] const game::Simulation& simulation() const {
        return world_->get_simulation();
    }
    // The game's world, for the game's own to look at.
    [[nodiscard]] const game::FollowerWorld& world() const {
        return *world_;
    }

    // The parts of the simulation it holds, lowest first.
    [[nodiscard]] const std::vector<game::PartId>& holds() const {
        return holds_;
    }

private:
    std::unique_ptr<game::FollowerWorld> world_;
    bool begun_ = false;
    std::vector<game::PartId> holds_;
};

} // namespace session
