#pragma once

#include "render/renderer.h"
#include "sim/answers.h"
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

    // Call after every tick.
    void update(const sim::Simulation& simulation);

    // Returns nothing for an object that is held, unknown or without a look.
    [[nodiscard]] const sim::Look* find_look(sim::ObjectId object) const;

    // Returns null for an object without a body.
    [[nodiscard]] const std::vector<sim::Animation>* find_animations(sim::ObjectId object) const;

private:
    sim::Kinds kinds_;
    sim::Answers<std::optional<sim::Look>> looks_{&sim::Kind::get_look};
    sim::Answers<std::vector<sim::Animation>, sim::Values> animations_{&sim::Kind::get_animations};
    // Since when each body is off the ground, in ticks.
    std::map<sim::ObjectId, int> air_ticks_;
};

// The body of a model is where it was in one of these.
enum class Frame : std::uint8_t { Current, Last };

[[nodiscard]] render::Mat4 make_box_transform(const sim::LookPart& box);

// `facing` is a direction along the ground, and east for an object without a
// body. Returns nothing without a look.
[[nodiscard]] std::vector<render::Instance>
create_look_instances(const StageState& state, sim::ObjectId object, const world::Position& view,
                      const world::Position& at, world::Vec3 facing = {1.0F, 0.0F, 0.0F},
                      Frame frame = Frame::Current);

// Lets the upscaler know how the same instances have moved since the last frame.
void add_motion(std::vector<render::Instance>& instances,
                const std::vector<render::Instance>& last_frame);

// Marks the object that the player would use.
void brighten(std::vector<render::Instance>& instances);

} // namespace client
