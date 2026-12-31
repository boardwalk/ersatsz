#include "client/objects_in_view.h"

#include "client/seat.h"
#include "client/stage_state.h"
#include "render/math.h"
#include "world/position.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <ranges>
#include <variant>

namespace client {

namespace {

// Sight lines are this thick, and may end this far before what they lead to, in metres.
constexpr float kSightRadius = 0.01F;
constexpr float kSightMargin = 0.1F;

struct ValueConverter {
    interface::ObjectValue operator()(const world::Vec3& vector) const {
        return render::Vec3(vector.x, vector.y, vector.z);
    }
    // Scripts could do nothing with a position or an orientation.
    interface::ObjectValue operator()(const world::Position& /*position*/) const {
        return {};
    }
    interface::ObjectValue operator()(const world::Orientation& /*orientation*/) const {
        return {};
    }
    template <typename Same> interface::ObjectValue operator()(const Same& value) const {
        return value;
    }
};

struct SimConverter {
    sim::Value operator()(const render::Vec3& vector) const {
        return world::Vec3(vector.x, vector.y, vector.z);
    }
    template <typename Same> sim::Value operator()(const Same& value) const {
        return value;
    }
};

float measure_length(world::Vec3 offset) {
    return std::hypot(offset.x, offset.y, offset.z);
}

// In metres above the object's position.
float find_top(const sim::Look& look, world::Orientation orientation) {
    const world::Vec3 up = world::rotate_back(orientation, {0.0F, 1.0F, 0.0F});
    float top = look.model ? std::max(look.model->height * up.y, 0.0F) : 0.0F;
    for (const auto& [is_round, size, middle, color] : look.parts) {
        const float across =
            is_round ? size.x
                     : std::abs(size.x * up.x) + std::abs(size.y * up.y) + std::abs(size.z * up.z);
        const float half = across * 0.5F;
        top = std::max(top, (middle.x * up.x) + (middle.y * up.y) + (middle.z * up.z) + half);
    }
    return top;
}

// Finds points on the screen from the seat's camera.
class Projection {
public:
    Projection(const Seat::Sight& sight, float aspect) : eye_(sight.camera.eye) {
        const world::Vec3 aim = world::get_offset(sight.camera.eye, sight.camera.aim);
        const world::Vec3 up = sight.camera.up;
        const render::Camera camera;
        near_ = camera.near;
        view_projection_ = render::make_perspective(camera.fov_y_radians + sight.camera.extra_fov,
                                                    aspect, camera.near, camera.far) *
                           render::make_look_at({}, {aim.x, aim.y, aim.z}, {up.x, up.y, up.z});
    }

    struct Point {
        float x = 0.0F;
        float y = 0.0F;

        [[nodiscard]] bool is_in_pane() const {
            return x >= 0.0F && x <= 1.0F && y >= 0.0F && y <= 1.0F;
        }
    };

    // As a share of the pane. Returns nothing for a point behind the camera.
    [[nodiscard]] std::optional<Point> find_on_screen(const world::Position& position) const {
        const world::Vec3 at = world::get_offset(eye_, position);
        const auto compute_row = [&](int row) {
            return (view_projection_.get(0, row) * at.x) + (view_projection_.get(1, row) * at.y) +
                   (view_projection_.get(2, row) * at.z) + view_projection_.get(3, row);
        };
        const float depth = compute_row(3);
        if (depth < near_) {
            return std::nullopt;
        }
        return Point{
            .x = 0.5F + (0.5F * compute_row(0) / depth),
            .y = 0.5F + (0.5F * compute_row(1) / depth),
        };
    }

private:
    world::Position eye_;
    render::Mat4 view_projection_;
    float near_ = 0.0F;
};

} // namespace

interface::ObjectValue read_object(const sim::Simulation& simulation, sim::ObjectId object,
                                   std::string_view name) {
    return std::visit(ValueConverter(), simulation.get_objects().read_value(object, name));
}

interface::ObjectValues read_object_values(const sim::Simulation& simulation,
                                           sim::ObjectId object) {
    interface::ObjectValues values;
    if (const sim::Values* found = simulation.get_objects().get_values(object)) {
        for (const auto& [name, value] : *found) {
            values.emplace_back(name, std::visit(ValueConverter(), value));
        }
    }
    return values;
}

sim::Values convert_to_sim(const interface::ObjectValues& values) {
    sim::Values converted;
    for (const auto& [name, value] : values) {
        sim::set_value(converted, name, std::visit(SimConverter(), value));
    }
    return converted;
}

std::vector<sim::ObjectId> find_held_objects(const sim::Simulation& simulation,
                                             sim::ObjectId holder) {
    return simulation.get_objects().get_held_objects(holder) |
           std::views::transform(&sim::ObjectInfo::id) | std::ranges::to<std::vector>();
}

std::vector<interface::ObjectInView> find_objects_in_view(const StageState& state, const Seat& seat,
                                                          float reach, float aspect) {
    struct Found {
        float depth = 0.0F; // from the camera
        interface::ObjectInView seen;
    };
    std::vector<Found> found;
    const std::optional<Seat::Sight> sight = seat.get_sight();
    if (!sight) {
        return {};
    }
    const sim::Simulation& simulation = state.connection->get_simulation();
    const Projection projection(*sight, aspect);
    const auto can_see = [&](const world::Position& point) {
        const world::Vec3 way = world::get_offset(sight->camera.eye, point);
        return simulation.measure_clear_distance(seat.get_character_id(), sight->camera.eye, way,
                                                 kSightRadius) >=
               measure_length(way) - kSightMargin;
    };
    const auto add = [&](sim::ObjectId object, const Placed& placed) {
        const world::Position& at = placed.position;
        const float distance = measure_length(world::get_offset(sight->feet, at));
        const sim::Look* const look = state.looks.find_look(object);
        if (look == nullptr || distance > reach) {
            return;
        }
        const float height = find_top(*look, placed.orientation);
        const world::Position top = world::add_offset(at, {0.0F, height, 0.0F});
        const world::Position middle = world::add_offset(at, {0.0F, height * 0.5F, 0.0F});
        const std::optional<Projection::Point> on_screen = projection.find_on_screen(top);
        const std::optional<Projection::Point> middle_on_screen = projection.find_on_screen(middle);
        if (!on_screen ||
            !(on_screen->is_in_pane() || (middle_on_screen && middle_on_screen->is_in_pane()))) {
            return;
        }
        // While the camera has yet to follow the character through a portal, the walls
        // around it are not known.
        const bool is_own = object == seat.get_character_id();
        found.push_back({
            .depth = measure_length(world::get_offset(sight->camera.eye, at)),
            .seen =
                {
                    .object = object,
                    .x = on_screen->x,
                    .y = on_screen->y,
                    .distance = distance,
                    .hidden = !is_own && (sight->is_crossing || !(can_see(top) || can_see(middle))),
                },
        });
    };
    add(seat.get_character_id(),
        {.position = sight->feet, .orientation = seat.get_drawn().orientation});
    for (const Seat* other : state.seats) {
        if (other != &seat) {
            add(other->get_character_id(), other->get_drawn());
        }
    }
    for (const StageState::OtherCharacter& other : state.other_characters) {
        add(other.id, {.position = other.drawn.feet, .orientation = other.drawn.orientation});
    }
    for (const auto& [id, object] : state.lying_objects.get_all()) {
        add(id, object.drawn);
    }
    std::ranges::stable_sort(found, std::ranges::greater(), &Found::depth);
    return found | std::views::transform(&Found::seen) | std::ranges::to<std::vector>();
}

} // namespace client
