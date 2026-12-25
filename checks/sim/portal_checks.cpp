#include "portal_checks.h"

#include "expect.h"
#include "game/object_messages.h"
#include "sim/input.h"
#include "sim/object.h"
#include "sim/sim.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cmath>
#include <utility>
#include <variant>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho = 1;
constexpr double kSite = 7.0;

// A character walks east to a portal 3 m ahead, which leads 8 m south of the
// start and turns whatever goes through from east to south.
class Doorway {
public:
    Doorway() : simulation_({make_floor()}, {}, {}, game::load_kinds()) {
        simulation_.add_character(kWho, start_);
        world::LevelObject portal = world::make_portal_object({
            .position = world::add_offset(start_, {3.0F, 0.0F, 0.0F}),
            .facing = 0,
            .to = world::add_offset(start_, {0.0F, 0.0F, 8.0F}),
            .quarter_turns = 1,
        });
        portal.values.emplace_back("site", kSite);
        send(game::make_object_message(portal, 0));
        simulation_.step({});
    }

    void remove_portal() {
        send({.at = start_, .name = "remove_site_objects", .values = {{"site", kSite}}});
        simulation_.step({});
    }
    // Stops as soon as it goes through a portal.
    void walk_east() {
        for (int tick = 0; tick < 2 * static_cast<int>(sim::kTicksPerSecond); ++tick) {
            if (simulation_.count_travels(kWho) > 0) {
                return;
            }
            simulation_.step({{kWho, sim::make_push_input(1.0F, 0.0F)}});
        }
    }

    [[nodiscard]] world::Vec3 get_feet() const {
        return world::get_offset(start_, simulation_.get_character(kWho).feet);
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

} // namespace

bool check_portals() {
    Expect expect;
    Doorway open;
    open.walk_east();
    const world::Vec3 out = open.get_feet();
    const sim::CharacterView walked = open.get_simulation().get_character(kWho);
    expect(open.get_simulation().count_travels(kWho) == 1 && std::abs(out.x) < 0.2F &&
               std::abs(out.z - 8.0F) < 0.2F,
           "a portal object does not lead where it says");
    expect(walked.velocity.z > 1.0F && std::abs(walked.velocity.x) < 0.1F && walked.facing.z > 0.9F,
           "a portal does not turn what goes through it");

    Doorway removed;
    removed.remove_portal();
    removed.walk_east();
    expect(removed.get_simulation().count_travels(kWho) == 0 && removed.get_feet().x > 4.0F &&
               removed.get_simulation().get_portals().empty(),
           "a removed portal still works");
    return expect.is_good();
}

} // namespace simcheck
