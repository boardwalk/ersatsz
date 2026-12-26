#include "collision_checks.h"

#include "game/object_messages.h"
#include "sim/collisions.h"
#include "sim/ids.h"
#include "sim/sim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <print>
#include <utility>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho = 1;

using Kind = sim::CollisionShape::Kind;

struct Bounds {
    world::Vec3 low;
    world::Vec3 high;
};

// The box around all shapes of a kind, relative to `at`.
Bounds measure_bounds(const sim::Collisions& collisions, Kind kind, const world::Position& at) {
    constexpr float kMost = std::numeric_limits<float>::max();
    Bounds bounds{.low = {kMost, kMost, kMost}, .high = {-kMost, -kMost, -kMost}};
    for (const sim::CollisionShape& each : collisions.shapes) {
        if (each.kind != kind) {
            continue;
        }
        // Nothing in this check is turned.
        const world::Vec3 middle = world::get_offset(at, each.place.position);
        for (const world::Vec3 corner : sim::make_triangles(each.shape)) {
            const world::Vec3 point = middle + corner;
            bounds.low = {std::min(bounds.low.x, point.x), std::min(bounds.low.y, point.y),
                          std::min(bounds.low.z, point.z)};
            bounds.high = {std::max(bounds.high.x, point.x), std::max(bounds.high.y, point.y),
                           std::max(bounds.high.z, point.z)};
        }
    }
    return bounds;
}

bool is_near(world::Vec3 a, world::Vec3 b) {
    // A round shape is drawn with flat faces, slightly inside it.
    constexpr float kClose = 0.03F;
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) < kClose;
}

} // namespace

bool check_collisions(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Simulation simulation(floor, {}, {}, game::load_kinds());
    simulation.add_character(kWho, at);
    const world::Position here = world::normalize(at);
    const world::Vec3 gate_offset(3.0F, 0.0F, 0.0F);
    const world::Vec3 gate_size(1.0F, 3.0F, 1.0F);
    const sim::Object gate_object{
        .id = sim::IdAllocator::kFirstId + 5,
        .kind = "gate",
        .owner = 0,
        .position = world::normalize(world::add_offset(at, gate_offset)),
        .values = {{"box", gate_size}},
        .velocity = {},
    };
    simulation.load_column({
        .column = {here.sector.x, 0, here.sector.z},
        .values = {},
        .objects = {gate_object},
    });
    // Its script looks for the ground when it puts something down.
    const sim::Object ball{
        .id = gate_object.id + 1,
        .kind = "ball",
        .owner = kWho,
        .position = here,
        .values = {},
        .velocity = {},
    };
    sim::CharacterObjects holding = simulation.remove_character(kWho);
    holding.held_objects.push_back(ball);
    simulation.add_character(std::move(holding));
    for (int tick = 0; tick < 50; ++tick) {
        simulation.step({});
    }
    static_cast<void>(
        simulation.send_request(kWho, "drop", {{"object", sim::ObjectRef{.id = ball.id}}}));
    simulation.step({});
    bool good = true;
    const auto expect = [&](bool right, const char* wrong) {
        if (!right) {
            std::println(stderr, "ersatsz-simcheck: in what collides, {}", wrong);
            good = false;
        }
    };
    const std::uint64_t hash = simulation.hash();
    const sim::Collisions found = simulation.get_collisions();
    const Bounds ground = measure_bounds(found, Kind::Ground, at);
    const world::Bounds piece = world::get_bounds(floor.front());
    expect(is_near(ground.low, world::get_offset(at, piece.low)) &&
               is_near(ground.high, world::get_offset(at, piece.low) + piece.size),
           "the floor is not where its piece is");
    const Bounds gate = measure_bounds(found, Kind::Object, at);
    expect(is_near(gate.low, gate_offset) && is_near(gate.high, gate_offset + gate_size),
           "the gate is not its box");
    const world::Vec3 feet = world::get_offset(at, simulation.get_character(kWho).feet);
    const Bounds body = measure_bounds(found, Kind::Character, at);
    const float width = sim::kCharacterRadius;
    const float height = 2.0F * (sim::kCharacterHalfHeight + sim::kCharacterRadius);
    expect(is_near(body.low, feet + world::Vec3(-width, 0.0F, -width)) &&
               is_near(body.high, feet + world::Vec3(width, height, width)),
           "the character is not a capsule standing on its feet");
    expect(found.contacts.size() == 1 && found.contacts.front().character == kWho &&
               found.contacts.front().normal.y > 0.99F,
           "a character on the ground touches something other than the floor below it");
    expect(found.queries.size() == 1 && found.queries.front().has_hit,
           "the script's test of the ground is missing, or one from an earlier tick is not");
    static_cast<void>(simulation.measure_clear_distance(kWho, at, {1.0F, 0.0F, 0.0F}, 0.1F));
    expect(simulation.get_collisions().queries.size() == 1,
           "there is a test that was not made in a tick, such as the camera's");
    // Down into the floor at an angle, which leaves only the way along it.
    const world::Position start =
        world::add_offset(simulation.get_character(kWho).feet, {0.0F, 0.5F, 0.0F});
    const world::Vec3 slid =
        world::get_offset(start, simulation.move_ball(kWho, start, {0.5F, -2.0F, 0.0F}, 0.2F));
    expect(std::abs(slid.x - 0.5F) < 0.01F && std::abs(slid.y + 0.3F) < 0.02F,
           "a ball does not slide along the floor");
    expect(simulation.hash() == hash, "asking changed the simulation");
    return good;
}

} // namespace simcheck
