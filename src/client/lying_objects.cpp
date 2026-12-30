#include "client/lying_objects.h"

#include "client/stage_state.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

bool is_jump(const world::Position& previous, const world::Position& latest,
             timing::TickRate tick_rate) {
    const world::Vec3 step = world::get_offset(previous, latest);
    return std::hypot(step.x, step.y, step.z) >
           kMaxSmoothSpeed * static_cast<float>(tick_rate.get_seconds());
}

world::Orientation interpolate_orientation(world::Orientation previous, world::Orientation latest,
                                           float tick_fraction) {
    // Closer than this, a straight line is the same.
    constexpr float kClose = 0.9995F;
    const float along = (previous.x * latest.x) + (previous.y * latest.y) +
                        (previous.z * latest.z) + (previous.w * latest.w);
    const float cos = std::min(std::abs(along), 1.0F);
    float from = 1.0F - tick_fraction;
    float to = tick_fraction;
    if (cos < kClose) {
        const float angle = std::acos(cos);
        from = std::sin(from * angle) / std::sin(angle);
        to = std::sin(to * angle) / std::sin(angle);
    }
    // The opposite numbers are the same orientation, but the long way round.
    to = along < 0.0F ? -to : to;
    return world::normalize({
        .x = (previous.x * from) + (latest.x * to),
        .y = (previous.y * from) + (latest.y * to),
        .z = (previous.z * from) + (latest.z * to),
        .w = (previous.w * from) + (latest.w * to),
    });
}

world::Position interpolate_position(const world::Position& previous, const world::Position& latest,
                                     float tick_fraction, timing::TickRate tick_rate) {
    return is_jump(previous, latest, tick_rate)
               ? latest
               : world::add_offset(previous, world::get_offset(previous, latest) *
                                                 std::min(tick_fraction, 1.0F));
}

void LyingObjects::update_tick(const sim::Simulation& simulation, const Looks& looks) {
    std::map<sim::ObjectId, Object> objects;
    for (const sim::ObjectInfo& object : simulation.get_objects().collect_infos()) {
        if (object.owner || simulation.has_body(object.id) ||
            looks.find_look(object.id) == nullptr) {
            continue;
        }
        const Placed at{.position = object.position, .orientation = object.orientation};
        const auto known = objects_.find(object.id);
        Object now{.previous = at, .latest = at, .drawn = at, .previously_drawn = at};
        if (known != objects_.end()) {
            now = known->second;
            now.previous = std::exchange(now.latest, at);
        }
        objects.emplace(object.id, now);
    }
    objects_ = std::move(objects);
}

void LyingObjects::update_frame(float tick_fraction, timing::TickRate tick_rate) {
    for (auto& [id, object] : objects_) {
        const Placed& previous = object.previous;
        const Placed& latest = object.latest;
        Placed now = latest;
        if (!is_jump(previous.position, latest.position, tick_rate)) {
            now = {
                .position = interpolate_position(previous.position, latest.position, tick_fraction,
                                                 tick_rate),
                .orientation = interpolate_orientation(previous.orientation, latest.orientation,
                                                       std::min(tick_fraction, 1.0F)),
            };
        }
        object.previously_drawn = std::exchange(object.drawn, now);
    }
}

} // namespace client
