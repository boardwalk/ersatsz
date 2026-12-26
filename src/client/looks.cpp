#include "client/looks.h"

#include "client/stage_state.h"
#include "game/object_messages.h"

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

// As the type Motion in the scripts, in order of name.
sim::Values describe_motion(const sim::CharacterView& body, int air_ticks) {
    return {
        {"air_seconds", static_cast<double>(air_ticks) / sim::kTicksPerSecond},
        {"on_ground", body.on_ground},
        {"rise", static_cast<double>(body.velocity.y)},
        {"speed", static_cast<double>(std::hypot(body.velocity.x, body.velocity.z))},
    };
}

} // namespace

Looks::Looks() : kinds_(game::load_kinds()) {}

void Looks::update(const sim::Simulation& simulation) {
    std::map<sim::ObjectId, int> air_ticks;
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        const auto kind = kinds_.find(object.kind);
        const sim::Values* values = simulation.get_values(object.id);
        if (object.owner == 0 && kind != kinds_.end() && values != nullptr) {
            static_cast<void>(looks_.ask(object.id, *kind->second, *values));
            if (simulation.has_character(object.id)) {
                const sim::CharacterView body = simulation.get_character(object.id);
                const auto before = air_ticks_.find(object.id);
                const int ticks = before != air_ticks_.end() ? before->second : 0;
                int& now = air_ticks[object.id];
                now = body.on_ground ? 0 : ticks + 1;
                static_cast<void>(
                    animations_.ask(object.id, *kind->second, *values, describe_motion(body, now)));
            }
        }
    }
    air_ticks_ = std::move(air_ticks);
    looks_.forget_unasked();
    animations_.forget_unasked();
}

const sim::Animation* Looks::find_animation(sim::ObjectId object) const {
    const std::optional<sim::Animation>* const animation = animations_.find(object);
    return animation != nullptr && *animation ? &**animation : nullptr;
}

const sim::Look* Looks::find_look(sim::ObjectId object) const {
    const std::optional<sim::Look>* const look = looks_.find(object);
    return look != nullptr && *look ? &**look : nullptr;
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
            .transform = place * render::make_transform(
                                     {part.middle.x, part.middle.y, part.middle.z}, {},
                                     {part.size.x * 0.5F, part.size.y * 0.5F, part.size.z * 0.5F}),
            .color = {part.color.x, part.color.y, part.color.z},
        });
    }
    const animation::Body* const body = state.bodies.find(object);
    if (!look->model || body == nullptr) {
        return instances;
    }
    const world::Vec3 color = look->model->color;
    for (const render::Mat4& box :
         frame == Frame::Current ? body->get_boxes() : body->get_previous_boxes()) {
        instances.push_back({
            .mesh = state.cube,
            .transform = place * box,
            .color = {color.x, color.y, color.z},
        });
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

void brighten(std::vector<render::Instance>& instances) {
    constexpr float kToWhite = 0.55F;
    const auto toward = [](float part) { return part + ((1.0F - part) * kToWhite); };
    for (render::Instance& instance : instances) {
        const render::Color color = instance.color;
        instance.color = {toward(color.r), toward(color.g), toward(color.b)};
    }
}

} // namespace client
