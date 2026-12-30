#include "client/looks.h"

#include "client/stage_state.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <utility>

namespace client {

namespace {

// Turns the x axis to a direction along the ground, using half-angle formulas.
render::Quat make_turn(world::Vec3 way) {
    const float half_cos = std::sqrt(std::max(0.0F, (1.0F + way.x) * 0.5F));
    const float half_sin = std::sqrt(std::max(0.0F, (1.0F - way.x) * 0.5F));
    return {0.0F, way.z > 0.0F ? -half_sin : half_sin, 0.0F, half_cos};
}

// Rounded, so that a script is not asked again for each tiny difference.
float measure_speed(const std::optional<world::Position>& from, const sim::BodyView& body,
                    float tick_seconds) {
    constexpr float kSteps = 10.0F; // in a metre a second
    const world::Vec3 way = from ? world::get_offset(*from, body.feet) : world::Vec3();
    const bool is_new = !from || std::hypot(way.x, way.y, way.z) > kMaxSmoothSpeed * tick_seconds;
    const float speed = is_new ? std::hypot(body.velocity.x, body.velocity.z)
                               : std::hypot(way.x, way.z) / tick_seconds;
    return std::round(speed * kSteps) / kSteps;
}

// As the type Motion in the scripts, in order of name.
sim::Values describe_motion(const sim::BodyView& body, float speed, double air_seconds,
                            double world_time) {
    return {
        {"air_seconds", air_seconds},
        {"on_ground", body.on_ground},
        {"rise", static_cast<double>(body.velocity.y)},
        {"speed", static_cast<double>(speed)},
        {"world_time", world_time},
    };
}

} // namespace

void Looks::update(const sim::Simulation& simulation) {
    kinds_ = simulation.get_kinds();
    std::map<sim::ObjectId, Movement> movements;
    const timing::TickRate tick_rate = simulation.get_tick_rate();
    const double world_time = simulation.get_world_time();
    const double last_turn = world_time - tick_rate.get_seconds();
    for (const sim::ObjectInfo& object : simulation.get_objects().collect_infos()) {
        const auto kind = kinds_->by_name.find(object.kind);
        const sim::Values* values = simulation.get_objects().get_values(object.id);
        if (!object.owner && kind != kinds_->by_name.end() && values != nullptr) {
            static_cast<void>(kinds_->looks.ask(object.id, *kind->second, *values));
            if (simulation.has_body(object.id)) {
                const sim::BodyView body = simulation.get_body(object.id);
                const auto before = movements_.find(object.id);
                const bool is_known = before != movements_.end();
                const Movement now{
                    .feet = body.feet,
                    .speed =
                        measure_speed(is_known ? std::optional(before->second.feet) : std::nullopt,
                                      body, static_cast<float>(tick_rate.get_seconds())),
                    .in_air_since =
                        body.on_ground
                            ? std::nullopt
                            : std::optional((is_known ? before->second.in_air_since : std::nullopt)
                                                .value_or(last_turn)),
                };
                movements.emplace(object.id, now);
                static_cast<void>(kinds_->animations.ask(
                    object.id, *kind->second, *values,
                    describe_motion(body, now.speed,
                                    world_time - now.in_air_since.value_or(world_time),
                                    last_turn)));
            }
        }
    }
    movements_ = std::move(movements);
    kinds_->looks.forget_unasked();
    kinds_->animations.forget_unasked();
}

float Looks::find_speed(sim::ObjectId object) const {
    const auto found = movements_.find(object);
    return found != movements_.end() ? found->second.speed : 0.0F;
}

const std::vector<sim::Animation>* Looks::find_animations(sim::ObjectId object) const {
    return kinds_ ? kinds_->animations.find(object) : nullptr;
}

const sim::Look* Looks::find_look(sim::ObjectId object) const {
    const std::optional<sim::Look>* const look = kinds_ ? kinds_->looks.find(object) : nullptr;
    return look != nullptr && *look ? &**look : nullptr;
}

render::Mat4 make_box_transform(const sim::LookPart& box) {
    return render::make_transform({box.middle.x, box.middle.y, box.middle.z}, {},
                                  {box.size.x * 0.5F, box.size.y * 0.5F, box.size.z * 0.5F});
}

std::vector<render::Instance> create_look_instances(const StageState& state, sim::ObjectId object,
                                                    const world::Position& view,
                                                    const world::Position& at, world::Vec3 facing,
                                                    Frame frame) {
    std::vector<render::Instance> instances;
    const sim::Look* const look = state.looks.find_look(object);
    if (look == nullptr) {
        return instances;
    }
    const world::Vec3 origin = world::get_offset(view, at);
    const render::Mat4 place = render::make_transform({origin.x, origin.y, origin.z},
                                                      make_turn(facing), {1.0F, 1.0F, 1.0F});
    for (const sim::LookPart& part : look->parts) {
        instances.push_back({
            .mesh = state.cube,
            .transform = place * make_box_transform(part),
            .color = {part.color.x, part.color.y, part.color.z},
        });
    }
    if (look->model) {
        state.bodies.add_instances(object, place, frame, state.cube, instances);
    }
    return instances;
}

void add_motion(std::vector<render::Instance>& instances,
                const std::vector<render::Instance>& last_frame) {
    if (instances.size() != last_frame.size()) {
        return;
    }
    for (auto&& [now, before] : std::views::zip(instances, last_frame)) {
        if (before.mesh.value == now.mesh.value) {
            now.previous_transform = before.transform;
        }
    }
}

void remove_parts_behind(std::vector<render::Instance>& instances,
                         const render::View::Plane& plane) {
    std::erase_if(instances, [&](const render::Instance& instance) {
        const auto measure = [&](int column) {
            const render::Mat4& to = instance.transform;
            return render::compute_dot(plane.normal,
                                       {to.get(column, 0), to.get(column, 1), to.get(column, 2)});
        };
        const float reach = std::abs(measure(0)) + std::abs(measure(1)) + std::abs(measure(2));
        return measure(3) + reach < plane.distance;
    });
}

void tint_instances(std::vector<render::Instance>& instances, const render::Rgba& tint,
                    render::MeshId skipped_mesh) {
    for (render::Instance& instance : instances) {
        if (instance.mesh.value == skipped_mesh.value) {
            continue;
        }
        const render::Color color = instance.color;
        instance.color = {
            std::lerp(color.r, tint.r, tint.a),
            std::lerp(color.g, tint.g, tint.a),
            std::lerp(color.b, tint.b, tint.a),
        };
    }
}

} // namespace client
