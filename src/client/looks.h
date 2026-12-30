#pragma once

#include "render/scene.h"
#include "sim/kinds.h"
#include "sim/object.h"
#include "sim/sim.h"

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace client {

struct StageState;

// Asks the scripts of kinds how to draw their objects.
class Looks {
public:
    // Call after every tick.
    void update(const sim::Simulation& simulation);

    // Null for an object that is held, unknown or without a look.
    [[nodiscard]] const sim::Look* find_look(sim::ObjectId object) const;

    // In metres a second along the ground. Unlike its velocity, walls slow it down.
    [[nodiscard]] float find_speed(sim::ObjectId object) const;

    [[nodiscard]] const std::vector<sim::Animation>* find_animations(sim::ObjectId object) const;

private:
    // Those of the simulation at the last update. Null before the first.
    sim::SharedKinds kinds_;
    struct Movement {
        world::Position feet;
        float speed = 0.0F;
        std::optional<double> in_air_since; // world time, in seconds
    };
    std::map<sim::ObjectId, Movement> movements_;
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

// Removes the boxes that are behind the plane as a whole.
void remove_parts_behind(std::vector<render::Instance>& instances,
                         const render::View::Plane& plane);

void tint_instances(std::vector<render::Instance>& instances, const render::Rgba& tint,
                    render::MeshId skipped_mesh);

} // namespace client
