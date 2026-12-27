#include "collision_checks.h"

#include "common/scripts.h"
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
    sim::Simulation simulation(floor, {}, {}, check::load_kinds());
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
    expect(simulation.hash() == hash, "asking changed the simulation");
    return good;
}

bool check_low_body(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Simulation simulation(floor, {}, {}, check::load_kinds());
    simulation.add_character(kWho, at);
    const world::Position place = world::normalize(world::add_offset(at, {2.0F, 0.0F, 0.0F}));
    const sim::Object low{
        .id = sim::IdAllocator::kFirstId + 5,
        .kind = "parcel",
        .owner = 0,
        .position = place,
        .values =
            {
                {"body_from", world::Vec3(0.0F, -0.25F, -0.5F)},
                {"body_radius", 0.5},
                {"body_to", world::Vec3(0.0F, -0.25F, 0.5F)},
                {"walks", true},
            },
        .velocity = {},
    };
    simulation.load_column({
        .column = {place.sector.x, 0, place.sector.z},
        .values = {},
        .objects = {low},
    });
    float highest = 0.0F;
    for (int tick = 0; tick < 60; ++tick) {
        simulation.step({{kWho, sim::make_push_input(1.0F, 0.0F)}}, {.characters_collide = true});
        const world::Position feet = simulation.get_character(kWho).feet;
        highest = std::max(highest, world::get_offset(at, feet).y);
    }
    const float way = world::get_offset(at, simulation.get_character(kWho).feet).x;
    if (way < 4.0F || highest < 0.2F || highest > 0.4F) {
        std::println(stderr,
                     "ersatsz-simcheck: a character gets {} m past a low body and {} m up, instead "
                     "of walking over it",
                     way, highest);
        return false;
    }
    return true;
}

bool check_pile(const std::vector<world::Piece>& floor, const world::Position& at) {
    constexpr sim::CharacterId kOther = 2;
    constexpr world::Vec3 kDown(0.0F, -0.25F, 0.0F);
    sim::Simulation simulation(floor, {}, {}, check::load_kinds());
    // Each lies across the feet of the other.
    const auto add = [&](sim::CharacterId who, world::Vec3 offset, world::Vec3 way) {
        simulation.add_character(who, world::add_offset(at, offset));
        sim::CharacterObjects body = simulation.remove_character(who);
        sim::set_value(body.character.values, sim::kBodyFrom, kDown + (way * 0.1F));
        sim::set_value(body.character.values, sim::kBodyTo, kDown + way);
        sim::set_value(body.character.values, sim::kBodyRadius, 0.5);
        simulation.add_character(std::move(body));
    };
    add(kWho, {}, {-1.0F, 0.0F, 0.0F});
    add(kOther, {-0.5F, 1.0F, 0.0F}, {0.0F, 0.0F, -1.0F});
    for (int tick = 0; tick < 120; ++tick) {
        simulation.step({}, {.characters_collide = true});
    }
    const float low = world::get_offset(at, simulation.get_character(kWho).feet).y;
    const float high = world::get_offset(at, simulation.get_character(kOther).feet).y;
    if (std::abs(low) > 0.05F || high < 0.2F || high > 0.4F) {
        std::println(stderr,
                     "ersatsz-simcheck: two low bodies in a pile are {} m and {} m above the floor",
                     low, high);
        return false;
    }
    return true;
}

bool check_longest_tick() {
    constexpr world::Cell kMiddle(40, 80, 40);
    const std::vector<world::Piece> floor = {
        world::make_grid_piece(world::Shape::Box, {.low = kMiddle, .size = {8, 1, 8}}),
    };
    const world::Position top =
        world::add_offset(world::make_position(kMiddle), {2.0F, world::kCellSize, 2.0F});
    const timing::TickRate slowest(timing::TickRate::kLowest);
    sim::Simulation simulation(floor, {}, {}, check::load_kinds());
    simulation.set_clock({.tick_rate = slowest, .tick = 0, .time = 0.0});
    simulation.add_character(kWho, world::add_offset(top, {0.0F, 100.0F, 0.0F}));
    float fastest = 0.0F;
    for (std::uint64_t tick = 0; tick < slowest.convert_to_ticks(5.0); ++tick) {
        simulation.step({}, {});
        fastest = std::max(fastest, -simulation.get_character(kWho).velocity.y);
    }
    const float above = world::get_offset(top, simulation.get_character(kWho).feet).y;
    // It moves many times the floor's height in a tick, or this checks nothing.
    const bool is_fast =
        fastest * static_cast<float>(slowest.get_seconds()) > 8.0F * world::kCellSize;
    if (!is_fast || std::abs(above) > 0.05F) {
        std::println(stderr,
                     "ersatsz-simcheck: a body falling at {} m/s in long ticks ends {} m above a "
                     "thin floor, instead of on it",
                     fastest, above);
        return false;
    }
    return true;
}

} // namespace simcheck
