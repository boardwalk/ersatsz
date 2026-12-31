#pragma once

#include "render/math.h"
#include "sim/sim.h"
#include "world/level.h"
#include "world/position.h"

// The doorways of portals, as the client sees them, and whoever goes through one.
namespace client {

constexpr float kDoorwayThickness = 0.04F; // in metres

// The direction through the doorway, away from `place`.
[[nodiscard]] world::Vec3 get_way_through(const world::Portal& portal,
                                          const world::Position& place);

// True once a camera that goes through along `way` is in the opening, or almost. One that is
// already beyond the doorway, but beside it, cannot go through it.
[[nodiscard]] bool is_passing(const world::Portal& portal, world::Vec3 way,
                              const world::Position& eye);

[[nodiscard]] world::Position get_middle(const sim::BodyView& body);

// True if a part of a body with this middle may be through the doorway, such as a hand or
// what it holds.
[[nodiscard]] bool is_in_doorway(const world::Portal& portal, const world::Position& middle);

[[nodiscard]] sim::BodyView move_through(sim::BodyView character, const world::Portal& portal);
// The character as if it were still on the side that it came from.
[[nodiscard]] sim::BodyView move_back_through(sim::BodyView character, const world::Portal& portal);

// Returns the place that a camera goes to next, on its way through: first in front of the
// opening, and then straight through it.
[[nodiscard]] world::Position find_pass_goal(const world::Portal& portal, world::Vec3 way,
                                             const world::Position& eye);

// The transform of a unit cube to the doorway, measured from `view`.
[[nodiscard]] render::Mat4 get_doorway_transform(const world::Portal& portal,
                                                 const world::Position& view);

} // namespace client
