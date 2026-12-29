#include "client/lying_objects.h"

#include "client/looks.h"
#include "client/stage_state.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace client {

bool is_jump(const world::Position& previous, const world::Position& latest,
             timing::TickRate tick_rate) {
    const world::Vec3 step = world::get_offset(previous, latest);
    return std::hypot(step.x, step.y, step.z) >
           kMaxSmoothSpeed * static_cast<float>(tick_rate.get_seconds());
}

world::Vec3 interpolate_facing(world::Vec3 previous, world::Vec3 latest, float tick_fraction) {
    const float from = std::atan2(previous.z, previous.x);
    float turn = std::atan2(latest.z, latest.x) - from;
    constexpr float kPi = std::numbers::pi_v<float>;
    if (turn > kPi) {
        turn -= 2.0F * kPi;
    } else if (turn < -kPi) {
        turn += 2.0F * kPi;
    }
    const float facing = from + (turn * tick_fraction);
    return {std::cos(facing), 0.0F, std::sin(facing)};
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
        if (object.owner || simulation.has_character(object.id) ||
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

void LyingObjects::update_frame(float tick_fraction, timing::TickRate tick_rate) {
    for (auto& [id, object] : objects_) {
        object.previously_drawn =
            std::exchange(object.drawn, interpolate_position(object.previous, object.latest,
                                                             tick_fraction, tick_rate));
    }
}

} // namespace client
