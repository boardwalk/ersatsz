#include "client/looks.h"

#include "client/stage_state.h"
#include "game/object_messages.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

namespace {

// Turns the x axis to a direction along the ground, using half-angle formulas.
render::Quat make_turn(world::Vec3 way) {
    const float half_cos = std::sqrt(std::max(0.0F, (1.0F + way.x) * 0.5F));
    const float half_sin = std::sqrt(std::max(0.0F, (1.0F - way.x) * 0.5F));
    return {0.0F, way.z > 0.0F ? -half_sin : half_sin, 0.0F, half_cos};
}

} // namespace

Looks::Looks() : kinds_(game::load_kinds()) {}

void Looks::update(const sim::Simulation& simulation) {
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        const auto kind = kinds_.find(object.kind);
        const sim::Values* values = simulation.get_values(object.id);
        if (object.owner == 0 && kind != kinds_.end() && values != nullptr) {
            static_cast<void>(looks_.ask(object.id, *kind->second, *values));
        }
    }
    looks_.forget_unasked();
}

const sim::Look* Looks::find_look(sim::ObjectId object) const {
    const std::optional<sim::Look>* const look = looks_.find(object);
    return look != nullptr && *look ? &**look : nullptr;
}

std::vector<render::Instance> create_look_instances(const StageState& state, const sim::Look* look,
                                                    const world::Position& view,
                                                    const world::Position& at, world::Vec3 facing) {
    std::vector<render::Instance> instances;
    if (look == nullptr) {
        return instances;
    }
    const world::Vec3 origin = world::get_offset(view, at);
    const render::Quat turn = make_turn(facing);
    for (const sim::LookPart& part : look->parts) {
        const world::Vec3 middle = part.middle;
        const render::Vec3 place(origin.x + (middle.x * facing.x) - (middle.z * facing.z),
                                 origin.y + middle.y,
                                 origin.z + (middle.x * facing.z) + (middle.z * facing.x));
        // The cube is 2 m wide, and the capsule as large as a character.
        const bool is_box = part.shape == sim::LookShape::Box;
        const float wide = is_box ? 2.0F : 2.0F * sim::kCharacterRadius;
        const float high =
            is_box ? 2.0F : 2.0F * (sim::kCharacterRadius + sim::kCharacterHalfHeight);
        instances.push_back({
            .mesh = is_box ? state.cube : state.capsule,
            .transform = render::make_transform(
                place, turn, {part.size.x / wide, part.size.y / high, part.size.z / wide}),
            .color = {part.color.x, part.color.y, part.color.z},
        });
    }
    return instances;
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
