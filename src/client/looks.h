#pragma once

#include "render/renderer.h"
#include "sim/object.h"
#include "sim/sim.h"

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace client {

struct StageState;

// Asks the scripts of kinds how to draw their objects. It has its own copy of
// the scripts, so drawing cannot change the simulation.
class Looks {
public:
    Looks();

    // Call after every tick. Asks a script about new objects, and again when a
    // value that it read has changed.
    void update(const sim::Simulation& simulation);

    // Returns nothing for an object that is held, unknown or without a look.
    [[nodiscard]] const sim::Look* find_look(sim::ObjectId object) const;

private:
    struct Known {
        std::optional<sim::Look> look;
        // Of the last update that found the object in the world.
        std::uint64_t update = 0;
    };
    sim::Kinds kinds_;
    std::map<sim::ObjectId, Known> known_;
    std::uint64_t updates_ = 0;
};

// `facing` is a direction along the ground, and east for an object without a
// body. Returns nothing without a look.
[[nodiscard]] std::vector<render::Instance>
create_look_instances(const StageState& state, const sim::Look* look, const world::Position& view,
                      const world::Position& at, world::Vec3 facing = {1.0F, 0.0F, 0.0F});

// Marks the object that the player would use.
void brighten(std::vector<render::Instance>& instances);

} // namespace client
