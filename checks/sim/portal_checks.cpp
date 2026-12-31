#include "portal_checks.h"
#include "common/scripts.h"

#include "expect.h"
#include "game/object_messages.h"
#include "sim/input.h"
#include "sim/object.h"
#include "sim/sim.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cmath>
#include <numbers>
#include <utility>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho{1};

// A character walks east to a portal 3 m ahead, which leads 8 m south of the
// start and turns whatever goes through from east to south.
class Doorway {
public:
    Doorway() : simulation_({make_floor()}, {}, {}, check::load_kinds()) {
        simulation_.add_character(kWho, start_);
        const world::LevelObject portal = world::make_portal_object({
            .position = world::add_offset(start_, {3.0F, 0.0F, 0.0F}),
            .orientation = {},
            .to = world::add_offset(start_, {0.0F, 0.0F, 8.0F}),
            .turn = world::make_orientation(-0.5F * std::numbers::pi_v<float>, 0.0F, 0.0F),
        });
        send(game::make_object_message(portal, 0));
        simulation_.step({});
    }

    // Stops as soon as it goes through a portal.
    void walk_east() {
        for (int tick = 0; tick < 2 * static_cast<int>(timing::TickRate::kDefault); ++tick) {
            if (simulation_.count_travels(kWho) > 0) {
                return;
            }
            simulation_.step({{kWho, sim::make_push_input(1.0F, 0.0F)}});
        }
    }

    [[nodiscard]] world::Vec3 get_feet() const {
        return world::get_offset(start_, simulation_.get_body(kWho).feet);
    }
    [[nodiscard]] const sim::Simulation& get_simulation() const {
        return simulation_;
    }

private:
    static world::Piece make_floor() {
        return world::make_grid_piece(
            world::Shape::Box, {.low = kBase + world::Cell(-40, -2, -40), .size = {80, 2, 80}},
            world::Surface::Stone, world::Side::East);
    }
    void send(game::PartitionMessage message) {
        simulation_.send_to_partition(message.at, std::move(message.name),
                                      std::move(message.values));
    }

    static constexpr world::Cell kBase{100, 40, 100};
    world::Position start_ = world::make_position(kBase);
    sim::Simulation simulation_;
};

// A ball falls through a hole that lies in the air and leads to an upright doorway. It must
// come out forwards, at about the speed of its fall, instead of downwards.
bool is_fall_turned_forwards() {
    const world::Position hole = world::make_position({100, 60, 100});
    const world::Position far = world::add_offset(hole, {0.0F, 0.0F, 12.0F});
    sim::Simulation simulation({}, {}, {}, check::load_kinds());
    // The bodies near a character move.
    simulation.add_character(kWho, world::add_offset(hole, {-4.0F, 0.0F, 0.0F}));
    const world::Orientation down =
        world::make_orientation(0.0F, -0.5F * std::numbers::pi_v<float>, 0.0F);
    const world::LevelObject portal = world::make_portal_object(
        {.position = hole, .orientation = down, .to = far, .turn = world::invert(down)});
    const world::LevelObject ball{
        .kind = "block",
        .position = world::add_offset(hole, {1.5F, 2.0F, 0.0F}),
        .values = {{"radius", 0.3}},
        .orientation = {},
    };
    for (const world::LevelObject& object : {portal, ball}) {
        game::PartitionMessage message = game::make_object_message(object, 0);
        simulation.send_to_partition(message.at, std::move(message.name),
                                     std::move(message.values));
    }
    for (int tick = 0; tick < 2 * static_cast<int>(timing::TickRate::kDefault); ++tick) {
        simulation.step({});
        for (const sim::ObjectInfo& object : simulation.get_objects().collect_infos()) {
            if (object.kind == "block" && simulation.count_travels(object.id) > 0) {
                const sim::BodyView body = simulation.get_body(object.id);
                const world::Vec3 out = world::get_offset(far, body.feet);
                return out.x >= 0.0F && out.x < 0.3F && std::abs(out.y - 1.5F) < 0.1F &&
                       std::abs(out.z) < 0.1F && body.velocity.x > 5.0F &&
                       std::abs(body.velocity.y) < 0.5F;
            }
        }
    }
    return false;
}

} // namespace

bool check_portals() {
    Expect expect;
    Doorway open;
    open.walk_east();
    const world::Vec3 out = open.get_feet();
    const sim::BodyView walked = open.get_simulation().get_body(kWho);
    expect(open.get_simulation().count_travels(kWho) == 1 && std::abs(out.x) < 0.2F &&
               std::abs(out.z - 8.0F) < 0.2F,
           "a portal object does not lead where it says");
    expect(walked.velocity.z > 1.0F && std::abs(walked.velocity.x) < 0.1F &&
               world::get_forward(walked.orientation).z > 0.9F,
           "a portal does not turn what goes through it");
    expect(is_fall_turned_forwards(), "a hole does not turn a fall into a way forwards");
    return expect.is_good();
}

} // namespace simcheck
