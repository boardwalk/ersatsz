#include "collision_checks.h"

#include "common/scripts.h"
#include "sim/collisions.h"
#include "sim/ids.h"
#include "sim/sim.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <print>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho{1};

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
        .owner = {},
        .position = world::normalize(world::add_offset(at, gate_offset)),
        .values = {{"size", gate_size}},
        .velocity = {},
        .orientation = {},
        .angular_velocity = {},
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
        .orientation = {},
        .angular_velocity = {},
    };
    sim::CharacterObjects holding = simulation.remove_character(kWho);
    holding.held_objects.push_back(ball);
    simulation.add_character(std::move(holding));
    for (int tick = 0; tick < 50; ++tick) {
        simulation.step({});
    }
    static_cast<void>(simulation.send_request(kWho, "drop", {{"object", ball.id}}));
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
    const Bounds gate = measure_bounds(found, Kind::Still, at);
    expect(is_near(gate.low, gate_offset) && is_near(gate.high, gate_offset + gate_size),
           "the gate is not its box");
    const world::Vec3 feet = world::get_offset(at, simulation.get_body(kWho).feet);
    const Bounds body = measure_bounds(found, Kind::Moving, at);
    const float width = check::kBodyRadius;
    const float height = check::kBodyHeight;
    // Its script holds it this far above its feet.
    constexpr float kLegs = 0.55F;
    expect(is_near(body.low, feet + world::Vec3(-width, kLegs, -width)) &&
               is_near(body.high, feet + world::Vec3(width, height, width)),
           "the character is not a capsule above its feet");
    expect(found.contacts.empty(), "a character that stands touches something");
    // One when it puts the ball down, and one to stand.
    expect(found.queries.size() == 2 && found.queries.front().has_hit,
           "the script's tests of the ground are missing, or one from an earlier tick is not");
    static_cast<void>(simulation.measure_clear_distance(kWho, at, {1.0F, 0.0F, 0.0F}, 0.1F));
    expect(simulation.get_collisions().queries.size() == 2,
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
        .owner = {},
        .position = place,
        .values = {{"is_log", true}},
        .velocity = {},
        .orientation = {},
        .angular_velocity = {},
    };
    simulation.load_column({
        .column = {place.sector.x, 0, place.sector.z},
        .values = {},
        .objects = {low},
    });
    float highest = 0.0F;
    for (int tick = 0; tick < 60; ++tick) {
        simulation.step({{kWho, sim::make_push_input(1.0F, 0.0F)}});
        const world::Position feet = simulation.get_body(kWho).feet;
        highest = std::max(highest, world::get_offset(at, feet).y);
    }
    const float way = world::get_offset(at, simulation.get_body(kWho).feet).x;
    if (way < 4.0F || highest < 0.2F || highest > 0.4F) {
        std::println(stderr,
                     "ersatsz-simcheck: a character gets {} m past a low body and {} m up, instead "
                     "of walking over it",
                     way, highest);
        return false;
    }
    return true;
}

namespace {

// Fast enough to hit two walls at the same moment in many of the runs below.
sim::Kinds load_fast_kinds() {
    constexpr std::string_view kSpeed = "RUN_SPEED = 6";
    script::Scripts scripts = *check::get_scripts();
    std::string& character = scripts.at("kinds/character");
    character.replace(character.find(kSpeed), kSpeed.size(), "RUN_SPEED = 12");
    return sim::load_kinds(std::make_shared<const script::Scripts>(std::move(scripts)));
}

} // namespace

bool check_flush_walls() {
    // The floor, and a wall of two pieces.
    const std::vector<world::Box> boxes = {
        {.low = {0, 8, 0}, .size = {128, 2, 128}},
        {.low = {86, 10, 0}, .size = {4, 2, 128}},
        {.low = {86, 12, 20}, .size = {4, 8, 80}},
    };
    sim::PlacedPieces placed;
    for (const world::Box& box : boxes) {
        placed.groups.push_back({
            .id = placed.groups.size() + 1,
            .pieces = {world::make_grid_piece(world::Shape::Box, box)},
        });
    }
    const auto find_placed = [&](world::Cell, world::Cell) { return placed; };
    const world::Position above = world::make_position({20, 60, 20});
    const sim::Input input = sim::make_push_input(0.95F, 0.3F);
    int differing = 0;
    for (int start = 0; start < 30; ++start) {
        sim::Simulation changed({}, {}, find_placed, load_fast_kinds());
        changed.add_character(kWho,
                              world::add_offset(world::make_position({66, 10, 66}),
                                                {0.013F * static_cast<float>(start), 0.0F, 0.0F}));
        // They come one after the other, far from the wall.
        for (const std::uint64_t number : {1U, 2U}) {
            changed.load_column({
                .column = {above.sector.x, 0, above.sector.z},
                .values = {},
                .objects =
                    {
                        {
                            .id = sim::IdAllocator::kFirstId + number,
                            .kind = "gate",
                            .owner = {},
                            .position = above,
                            .values = {{"size", world::Vec3(1.0F, 1.0F, 1.0F)}},
                            .velocity = {},
                            .orientation = {},
                            .angular_velocity = {},
                        },
                    },
            });
        }
        for (int tick = 0; tick < 20; ++tick) {
            changed.step({});
        }
        sim::Simulation restored({}, {}, find_placed, load_fast_kinds());
        restored.set_clock(changed.get_clock());
        bool same = restored.restore(changed.save());
        for (int tick = 0; tick < 120 && same; ++tick) {
            changed.step({{kWho, input}});
            restored.step({{kWho, input}});
            same = changed.hash() == restored.hash();
        }
        differing += same ? 0 : 1;
    }
    if (differing > 0) {
        std::println(stderr,
                     "ersatsz-simcheck: {} of 30 runs into a wall of two pieces depend on what was "
                     "solid before",
                     differing);
    }
    return differing == 0;
}

bool check_changing_body(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Simulation simulation(floor, {}, {}, check::load_kinds());
    simulation.add_character(kWho, at);
    const world::Position place = world::normalize(world::add_offset(at, {1.2F, 0.0F, 0.0F}));
    simulation.load_column({
        .column = {place.sector.x, 0, place.sector.z},
        .values = {},
        .objects =
            {
                {
                    .id = sim::IdAllocator::kFirstId + 6,
                    .kind = "balloon",
                    .owner = {},
                    .position = place,
                    .values = {},
                    .velocity = {},
                    .orientation = {},
                    .angular_velocity = {},
                },
            },
    });
    const sim::Inputs pushes = {{kWho, sim::make_push_input(0.5F, 0.0F)}};
    float furthest = 0.0F;
    float nearest = 10.0F;
    for (int start = 0; start < 60; ++start) {
        simulation.step(pushes);
        const float east = world::get_offset(at, simulation.get_body(kWho).feet).x;
        furthest = std::max(furthest, east);
        nearest = start > 20 ? std::min(nearest, east) : nearest;
        sim::Simulation other(floor, {}, {}, check::load_kinds());
        other.set_clock(simulation.get_clock());
        sim::Simulation same(floor, {}, {}, check::load_kinds());
        same.set_clock(simulation.get_clock());
        const sim::Snapshot now = simulation.save();
        bool matches = other.restore(now) && same.restore(now);
        // Goes on, back, and on again.
        for (int tick = 0; tick < 10; ++tick) {
            same.step(pushes);
        }
        matches = matches && same.restore(now);
        for (int tick = 0; tick < 10; ++tick) {
            same.step(pushes);
            other.step(pushes);
        }
        if (!matches || same.hash() != other.hash()) {
            std::println(stderr, "ersatsz-simcheck: a body that changes its shape depends on what "
                                 "came before a snapshot");
            return false;
        }
    }
    if (furthest - nearest < 0.2F) {
        std::println(stderr, "ersatsz-simcheck: a body that swells pushes a character only {} m",
                     furthest - nearest);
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
    simulation.set_clock({.tick_rate = slowest, .tick = {}, .time = 0.0});
    simulation.add_character(kWho, world::add_offset(top, {0.0F, 100.0F, 0.0F}));
    float fastest = 0.0F;
    for (std::uint64_t tick = 0; tick < slowest.convert_to_ticks(5.0); ++tick) {
        simulation.step({});
        fastest = std::max(fastest, -simulation.get_body(kWho).velocity.y);
    }
    const float above = world::get_offset(top, simulation.get_body(kWho).feet).y;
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
