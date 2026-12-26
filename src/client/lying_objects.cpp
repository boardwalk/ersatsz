#include "client/lying_objects.h"

#include "client/looks.h"
#include "client/stage_state.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

world::Position interpolate_position(const world::Position& previous, const world::Position& latest,
                                     float tick_fraction) {
    const world::Vec3 step = world::get_offset(previous, latest);
    return std::hypot(step.x, step.y, step.z) <= kMaxSmoothStep
               ? world::add_offset(previous, step * std::min(tick_fraction, 1.0F))
               : latest;
}

void LyingObjects::update_tick(const sim::Simulation& simulation, const Looks& looks) {
    std::map<sim::ObjectId, Object> objects;
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        if (object.owner != 0 || simulation.has_character(object.id) ||
            looks.find_look(object.id) == nullptr) {
            continue;
        }
        const world::Position& at = object.position;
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

void LyingObjects::update_frame(float tick_fraction) {
    for (auto& [id, object] : objects_) {
        object.previously_drawn = std::exchange(
            object.drawn, interpolate_position(object.previous, object.latest, tick_fraction));
    }
}

} // namespace client
