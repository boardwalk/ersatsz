// Checks the simulation with inputs that are fixed in advance. A course, the
// first dungeon and a stretch of land are walked, and the walk is repeated in
// other ways: far across the world, going back and replaying, and from
// snapshots. Every tick must have the same hash. The hashes make the checksum
// that `build.py check` compares with the recorded one. It runs the small game in
// checks/small_game, so nothing here depends on the game. Run it from the
// repository's root. Usage: ersatsz-simcheck [TICKS]

#include "answer_checks.h"
#include "assets/assets.h"
#include "common/check.h"
#include "common/scripts.h"
#include "decay_checks.h"
#include "dungeon/first.h"
#include "dungeon/generator.h"
#include "game/object_messages.h"
#include "land/land.h"
#include "object_checks.h"
#include "physics/runtime.h"
#include "portal_checks.h"
#include "sim/hash.h"
#include "sim/ids.h"
#include "sim/sim.h"
#include "turn_checks.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <print>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t kRollbackTicks = 8;
// Going back after every tick would take too long.
constexpr std::size_t kRollbackEvery = 3;
constexpr std::size_t kNewSimulationEvery = 300;
constexpr std::size_t kNewSimulationTicks = 120;

// At the same height, because a partition measures heights from the sea.
constexpr world::Sector kFarAway(60'000, 0, -40'000);

// Characters besides the first. They get its input, or none if they stand.
struct Others {
    std::vector<world::Position> starts;
    bool stand = false;
};

struct Setup {
    world::Level level;
    // Only set if the ground is not all in the level's pieces.
    sim::GroundSource ground;
    sim::PlacedSource nearby;
    Others others = {};
    sim::Rules rules = {};
};

Setup make_dungeon_setup(world::Cell base) {
    return {.level = dungeon::make_first_dungeon(base), .ground = {}, .nearby = {}};
}

void send_objects(sim::Simulation& simulation, const world::Level& level) {
    for (game::PartitionMessage& heard : game::make_object_messages(level)) {
        simulation.send_to_partition(heard.at, std::move(heard.name), std::move(heard.values));
    }
}

std::size_t count_of(const sim::Snapshot& snapshot, std::string_view kind) {
    return static_cast<std::size_t>(
        std::ranges::count(snapshot.objects.objects, kind, &sim::Object::kind));
}

std::size_t count_held_by(const sim::Snapshot& snapshot, sim::ObjectId holder) {
    return static_cast<std::size_t>(
        std::ranges::count(snapshot.objects.objects, holder, &sim::Object::owner));
}

// The first character of each run. Any others have the numbers after it.
constexpr sim::CharacterId kWho{1};

sim::Simulation make_simulation(const Setup& setup) {
    sim::Simulation simulation(setup.level.pieces, setup.ground, setup.nearby, check::load_kinds());
    send_objects(simulation, setup.level);
    simulation.add_character(kWho, setup.level.start);
    sim::CharacterId next = kWho;
    for (const world::Position& start : setup.others.starts) {
        next = next + 1;
        simulation.add_character(next, start);
    }
    return simulation;
}

sim::Inputs give_all_input(const Setup& setup, const sim::Input& input) {
    sim::Inputs inputs;
    inputs[kWho] = input;
    for (std::size_t other = 1; other <= setup.others.starts.size(); ++other) {
        inputs[kWho + other] = setup.others.stand ? sim::Input{} : input;
    }
    return inputs;
}

// Makes the level appear only as the character comes near, as a place
// does.
Setup make_setup(const world::Level& level) {
    struct Group {
        std::uint64_t id = 0;
        world::Cell low;
        world::Cell high;
        std::vector<world::Piece> pieces;
    };
    std::vector<Group> groups;
    for (auto& [chunk, pieces] : world::split_by_chunk(level.pieces)) {
        Group group{.id = groups.size(), .low = chunk, .high = chunk, .pieces = pieces};
        for (const world::Piece& piece : pieces) {
            const world::Bounds bounds = world::get_bounds(piece);
            const world::Cell low = world::get_cell(bounds.low);
            const world::Cell high =
                world::get_cell(world::add_offset(bounds.low, bounds.size)) + world::Cell(1, 0, 1);
            group.low = {std::min(group.low.x, low.x), 0, std::min(group.low.z, low.z)};
            group.high = {std::max(group.high.x, high.x), 0, std::max(group.high.z, high.z)};
        }
        groups.push_back(std::move(group));
    }
    const auto over = [](world::Cell low, world::Cell high, world::Cell a, world::Cell b) {
        return low.x < b.x && a.x < high.x && low.z < b.z && a.z < high.z;
    };
    world::Level given = level;
    given.pieces.clear();
    return {
        .level = std::move(given),
        .ground = {},
        .nearby =
            [groups = std::move(groups), over](world::Cell low, world::Cell high) {
                sim::PlacedPieces placed;
                for (const Group& group : groups) {
                    if (over(low, high, group.low, group.high)) {
                        placed.groups.push_back({.id = group.id, .pieces = group.pieces});
                    }
                }
                return placed;
            },
    };
}

Setup make_land_setup() {
    world::Level level = land::make_trial_level(world::Cell(6000, 0, 2000), 768, 4, 11);
    const world::Land land = level.land.value_or(world::Land{});
    return {
        .level = std::move(level),
        .ground =
            [land = world::Land(land)](world::Cell chunk) {
                return sim::ChunkGround{
                    .pieces = land::make_ground_pieces(land, chunk.x, chunk.z, world::kChunkCells,
                                                       world::kChunkCells),
                    .faces = {},
                };
            },
        .nearby = {},
    };
}

// East for 80 m and back for 30 m, to return to ground that was left, and then
// south-east.
sim::Input get_land_input(std::size_t tick) {
    constexpr float kHalf = 90.0F / 127.0F;
    sim::Input input = sim::make_push_input(kHalf, kHalf);
    if (tick < 800) {
        input = sim::make_push_input(1.0F, 0.0F);
    } else if (tick < 1100) {
        input = sim::make_push_input(-1.0F, 0.0F);
    }
    if (tick % 97 < 4) {
        sim::push_control(input, sim::kJumpControl);
    }
    return input;
}
constexpr std::size_t kLandTicks = 1800;

// The course is made here, and not by the dungeon code, so that its hashes stay
// the same when dungeons change.
constexpr world::Cell kCourseBase(4096 - 60, 40, 3000);
constexpr std::int32_t kCourseLong = 192;
constexpr std::int32_t kCourseWide = 12;

// A corridor to the east, over a sector line: a ramp up and down, a ball, a
// gate that takes it, a portal further along, and one back to the start.
world::Level make_course(world::Cell base) {
    world::Level made;
    const auto put = [&](world::Cell low, world::Cell size, world::Shape shape, world::Side high) {
        made.pieces.push_back(world::make_grid_piece(shape, {.low = base + low, .size = size},
                                                     world::Surface::Stone, high));
    };
    const auto block = [&](world::Cell low, world::Cell size) {
        put(low, size, world::Shape::Box, world::Side::East);
    };
    // One piece for each chunk, so that a placed course appears in groups.
    for (std::int32_t x = -8; x < kCourseLong; x += world::kChunkCells) {
        block({x, -2, 0}, {std::min(world::kChunkCells, kCourseLong - x), 2, kCourseWide});
    }
    block({-8, 0, -2}, {kCourseLong + 8, 4, 2});
    block({-8, 0, kCourseWide}, {kCourseLong + 8, 4, 2});
    block({-10, 0, -2}, {2, 4, kCourseWide + 4});
    block({kCourseLong, 0, -2}, {2, 12, kCourseWide + 4});
    put({24, 0, 0}, {8, 2, kCourseWide}, world::Shape::Ramp, world::Side::East);
    block({32, 0, 0}, {8, 2, kCourseWide});
    put({40, 0, 0}, {8, 2, kCourseWide}, world::Shape::Ramp, world::Side::West);
    const std::int32_t middle = kCourseWide / 2;
    made.objects.push_back({
        .kind = "gate",
        .position = world::make_position(base + world::Cell(90, 0, 0)),
        .values = {{"box", world::convert_to_metres({2, 6, kCourseWide})}},
    });
    made.objects.push_back({
        .kind = "ball",
        .position = world::make_position(base + world::Cell(70, 0, middle)),
        .values = {},
    });
    made.objects.push_back(world::make_portal_object({
        .position = world::make_position(base + world::Cell(120, 0, middle)),
        .facing = {1.0F, 0.0F, 0.0F},
        .to = world::make_position(base + world::Cell(128, 0, middle)),
        .turn = 0.0F,
    }));
    made.objects.push_back(world::make_portal_object({
        .position = world::make_position(base + world::Cell(150, 0, middle)),
        .facing = {1.0F, 0.0F, 0.0F},
        .to = world::make_position(base + world::Cell(6, 0, middle)),
        .turn = 0.0F,
    }));
    made.start = world::make_position(base + world::Cell(4, 0, middle));
    return made;
}

Setup make_course_setup(world::Cell base) {
    return {.level = make_course(base), .ground = {}, .nearby = {}};
}

sim::Input get_course_input(std::size_t tick) {
    sim::Input input = sim::make_push_input(1.0F, 0.0F);
    if (tick % 400 >= 100 && tick % 400 < 103) {
        sim::push_control(input, sim::kJumpControl);
    }
    return input;
}

// Turns three eighths of a circle every second and a half, to bump into things.
sim::Input get_wander_input(std::size_t tick) {
    using Way = std::array<float, 2>;
    constexpr float kHalf = 90.0F / 127.0F;
    constexpr std::array kWays = {
        Way{1.0F, 0.0F},  Way{kHalf, kHalf},   Way{0.0F, 1.0F},  Way{-kHalf, kHalf},
        Way{-1.0F, 0.0F}, Way{-kHalf, -kHalf}, Way{0.0F, -1.0F}, Way{kHalf, -kHalf},
    };
    const Way& way = kWays.at((tick / 90 * 3) % kWays.size());
    sim::Input input = sim::make_push_input(way.at(0), way.at(1));
    // The player also turns the camera, which steers.
    const float turned = (0.001F * static_cast<float>(tick % 500)) + 0.01F;
    sim::set_control(input, "camera", {turned, 0.0F, turned});
    if (tick % 71 < 3) {
        sim::push_control(input, sim::kJumpControl);
    }
    return input;
}
constexpr std::size_t kWanderTicks = 1800;

struct Journal {
    std::vector<sim::Input> inputs;
    std::vector<sim::Snapshot> snapshots; // snapshots[i] is the state before tick i
    std::vector<std::uint64_t> hashes;    // hashes[i] is the hash after tick i
    std::uint32_t falls = 0;
    world::Vec3 walked; // from the start to where the run ended
    // Each time, the character is handed from one partition to the next.
    std::uint32_t sectors_entered = 0;
};

void count_sector(Journal& journal, world::Sector& in, const sim::Simulation& simulation) {
    const world::Sector now = simulation.get_character(kWho).feet.sector;
    if (now != in) {
        journal.sectors_entered += 1;
        in = now;
    }
}

Journal make_reference_run(const Setup& setup, std::size_t ticks,
                           sim::Input (*inputs)(std::size_t)) {
    Journal journal;
    sim::Simulation simulation = make_simulation(setup);
    world::Sector in = simulation.get_character(kWho).feet.sector;
    for (std::size_t tick = 0; tick < ticks; ++tick) {
        sim::Input input = inputs(tick);
        if (tick % 5 == 0) {
            sim::push_control(input, sim::kUseControl);
        }
        journal.inputs.push_back(input);
        journal.snapshots.push_back(simulation.save());
        simulation.step(give_all_input(setup, input), setup.rules);
        journal.hashes.push_back(simulation.hash());
        count_sector(journal, in, simulation);
    }
    journal.falls = simulation.count_falls(kWho);
    journal.walked = world::get_offset(setup.level.start, simulation.get_character(kWho).feet);
    return journal;
}

struct Mismatches {
    std::uint64_t count = 0;
    std::size_t first_tick = 0;
};

void compare(Mismatches& mismatches, const sim::Simulation& simulation, const Journal& journal,
             std::size_t tick) {
    if (simulation.hash() != journal.hashes.at(tick)) {
        if (mismatches.count == 0) {
            mismatches.first_tick = tick;
        }
        mismatches.count += 1;
    }
}

bool report(const char* what, const Mismatches& mismatches) {
    if (mismatches.count == 0) {
        return true;
    }
    std::println(
        stderr,
        "ersatsz-simcheck: {}: {} ticks differ from the reference run, the first at tick {}", what,
        mismatches.count, mismatches.first_tick);
    return false;
}

Mismatches compare_far_away(const Setup& setup, const Journal& journal) {
    Mismatches mismatches;
    sim::Simulation simulation = make_simulation(setup);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        simulation.step(give_all_input(setup, journal.inputs.at(tick)), setup.rules);
        compare(mismatches, simulation, journal, tick);
    }
    return mismatches;
}

Mismatches compare_rollback(const Setup& setup, const Journal& journal) {
    Mismatches mismatches;
    sim::Simulation simulation = make_simulation(setup);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        simulation.step(give_all_input(setup, journal.inputs.at(tick)), setup.rules);
        compare(mismatches, simulation, journal, tick);
        if (tick % kRollbackEvery != 0 || tick < kRollbackTicks) {
            continue;
        }
        const std::size_t back_to = tick + 1 - kRollbackTicks;
        if (!simulation.restore(journal.snapshots.at(back_to))) {
            mismatches.count += 1;
            continue;
        }
        for (std::size_t replayed = back_to; replayed <= tick; ++replayed) {
            simulation.step(give_all_input(setup, journal.inputs.at(replayed)), setup.rules);
            compare(mismatches, simulation, journal, replayed);
        }
    }
    return mismatches;
}

Mismatches compare_from_snapshots(const Setup& setup, const Journal& journal) {
    Mismatches mismatches;
    for (std::size_t from = kNewSimulationEvery; from < journal.inputs.size();
         from += kNewSimulationEvery) {
        sim::Simulation simulation = make_simulation(setup);
        if (!simulation.restore(journal.snapshots.at(from))) {
            mismatches.count += 1;
            continue;
        }
        const std::size_t until = std::min(from + kNewSimulationTicks, journal.inputs.size());
        for (std::size_t tick = from; tick < until; ++tick) {
            simulation.step(give_all_input(setup, journal.inputs.at(tick)), setup.rules);
            compare(mismatches, simulation, journal, tick);
        }
    }
    return mismatches;
}

// The number of portals that a character has gone through.
double count_travels(const sim::Snapshot& snapshot, sim::ObjectId who) {
    const auto found = std::ranges::find(snapshot.objects.objects, who, &sim::Object::id);
    const sim::Value* used = found != snapshot.objects.objects.end()
                                 ? sim::find_value(found->values, sim::kTravels)
                                 : nullptr;
    const double* count = used != nullptr ? std::get_if<double>(used) : nullptr;
    return count != nullptr ? *count : 0.0;
}

// The ticks on which the ball was taken, the gate opened or a portal used.
std::vector<std::size_t> find_event_ticks(const Journal& journal) {
    std::vector<std::size_t> ticks;
    for (std::size_t tick = 0; tick + 1 < journal.snapshots.size(); ++tick) {
        const sim::Snapshot& was = journal.snapshots.at(tick);
        const sim::Snapshot& is = journal.snapshots.at(tick + 1);
        const sim::Snapshot::Character& before = was.characters.front();
        const sim::Snapshot::Character& after = is.characters.front();
        if (count_held_by(was, before.id) != count_held_by(is, after.id) ||
            count_of(was, "gate") != count_of(is, "gate") ||
            count_travels(was, before.id) != count_travels(is, after.id)) {
            ticks.push_back(tick);
        }
    }
    return ticks;
}

// Starts from a snapshot a second before each event, and runs to a second after
// it.
Mismatches compare_across_events(const Setup& setup, const Journal& journal,
                                 const std::vector<std::size_t>& ticks) {
    constexpr std::size_t kEitherSide = 60;
    Mismatches mismatches;
    for (const std::size_t event : ticks) {
        const std::size_t from = event > kEitherSide ? event - kEitherSide : 0;
        sim::Simulation simulation = make_simulation(setup);
        if (!simulation.restore(journal.snapshots.at(from))) {
            mismatches.count += 1;
            continue;
        }
        const std::size_t until = std::min(event + kEitherSide, journal.inputs.size());
        for (std::size_t tick = from; tick < until; ++tick) {
            simulation.step(give_all_input(setup, journal.inputs.at(tick)), setup.rules);
            compare(mismatches, simulation, journal, tick);
        }
    }
    return mismatches;
}

// Drops a character on slabs that are not on the grid, one of them tipped.
bool check_standing_on_turned() {
    bool good = true;
    const std::array turns = {
        world::Rotation{.x = 0, .y = 1, .z = 0, .w = 3},
        world::Rotation{.x = 1, .y = 3, .z = 0, .w = 12},
    };
    for (const world::Rotation turn : turns) {
        const world::Piece slab = {
            .shape = world::Shape::Box,
            .surface = world::Surface::Stone,
            .high_side = world::Side::East,
            .position = world::add_offset(world::make_position(world::Cell(40'001, 37, -30'003)),
                                          {0.3F, 0.1F, 0.17F}),
            .rotation = turn,
            .size = {6.0F, 1.0F, 6.0F},
            .corner_heights = {},
        };
        const world::Position top =
            world::add_offset(slab.position, world::rotate(slab.rotation, {3.0F, 1.0F, 3.0F}));
        sim::Simulation simulation({slab}, {}, {}, check::load_kinds());
        simulation.add_character(kWho, world::add_offset(top, {0.0F, 1.5F, 0.0F}));
        for (int tick = 0; tick < 180; ++tick) {
            simulation.step({});
        }
        const sim::CharacterView stood = simulation.get_character(kWho);
        const bool on_top =
            stood.on_ground &&
            world::is_inside(slab, world::add_offset(stood.feet, {0.0F, -0.1F, 0.0F})) &&
            !world::is_inside(slab, world::add_offset(stood.feet, {0.0F, 0.05F, 0.0F}));
        if (!on_top) {
            std::println(
                stderr,
                "ersatsz-simcheck: the character did not stop on a slab turned ({}, {}, {}, {})",
                turn.x, turn.y, turn.z, turn.w);
            good = false;
        }
    }
    return good;
}

// The physics bodies differ from those of the course given at the start, so the
// hashes do too, but the same events must happen.
bool check_placed_course(const Setup& given, std::size_t ticks, std::size_t events) {
    const Setup placed = make_setup(given.level);
    const Journal near = make_reference_run(placed, ticks, get_course_input);
    bool good = report("placed, going back and replaying", compare_rollback(placed, near));
    good = report("placed, loading into a new partition", compare_from_snapshots(placed, near)) &&
           good;
    const std::vector<std::size_t> near_events = find_event_ticks(near);
    good = report("placed, across a ball, a gate and a portal, loading into a new partition",
                  compare_across_events(placed, near, near_events)) &&
           good;
    if (near.falls != 0 || near_events.size() != events) {
        std::println(stderr, "ersatsz-simcheck: the walk along the placed course differs from the "
                             "walk along the course given at the start");
        good = false;
    }
    return good;
}

// The second character walks 2 m south of the first, clear of the ball and the
// portals.
Setup make_pair_setup(world::Cell base) {
    Setup setup = make_course_setup(base);
    setup.others.starts.push_back(world::add_offset(setup.level.start, {0.0F, 0.0F, 2.0F}));
    return setup;
}

// The first must walk exactly as it did alone, and the second must pass the
// gate that the first opened.
bool check_pair(std::size_t ticks, const Journal& alone, const Journal& together) {
    const Setup here = make_pair_setup(kCourseBase);
    bool good = report(
        "two together, in another part of the world",
        compare_far_away(make_pair_setup(kCourseBase + world::get_first_cell(kFarAway)), together));
    good =
        report("two together, going back and replaying", compare_rollback(here, together)) && good;
    good = report("two together, loading into a new partition",
                  compare_from_snapshots(here, together)) &&
           good;
    for (std::size_t tick = 0; tick < ticks; ++tick) {
        if (together.snapshots.at(tick).characters.at(0) !=
            alone.snapshots.at(tick).characters.at(0)) {
            std::println(stderr,
                         "ersatsz-simcheck: the character moves differently with another beside "
                         "it, from tick {}",
                         tick);
            good = false;
            break;
        }
    }
    const sim::Snapshot& end = together.snapshots.back();
    const sim::Snapshot::Character& second = end.characters.at(1);
    const world::Position& gate = here.level.objects.front().position;
    sim::Simulation simulation = make_simulation(here);
    if (!simulation.restore(end)) {
        return false;
    }
    const float past_gate = world::get_offset(gate, simulation.get_character(kWho + 1).feet).x;
    if (count_of(end, "gate") != 0 || count_of(end, "ball") != 0 ||
        count_held_by(end, second.id) != 0 || count_travels(end, second.id) != 0.0 ||
        past_gate < 20.0F) {
        std::println(stderr, "ersatsz-simcheck: a gate that one character opened is still closed "
                             "to another without the ball");
        good = false;
    }
    return good;
}

constexpr std::size_t kMeetTicks = 480;
// The second character stands in the first one's way, 0.3 m into the next
// sector.
Setup make_blocked_setup(world::Cell base) {
    Setup setup = make_course_setup(base);
    const world::Cell line(4096 - kCourseBase.x, 0, kCourseWide / 2);
    setup.others.starts.push_back(
        world::add_offset(world::make_position(base + line), {0.3F, 0.0F, 0.0F}));
    setup.others.stand = true;
    setup.rules.characters_collide = true;
    return setup;
}

// The first must stop without pushing the other, and walk through once
// characters do not collide.
bool check_blocked_walk(const Journal& met) {
    const Setup here = make_blocked_setup(kCourseBase);
    bool good = report(
        "two meeting, in another part of the world",
        compare_far_away(make_blocked_setup(kCourseBase + world::get_first_cell(kFarAway)), met));
    good = report("two meeting, going back and replaying", compare_rollback(here, met)) && good;
    good = report("two meeting, loading into a new partition", compare_from_snapshots(here, met)) &&
           good;
    sim::Simulation simulation = make_simulation(here);
    if (!simulation.restore(met.snapshots.back())) {
        return false;
    }
    const sim::CharacterView walker = simulation.get_character(kWho);
    const sim::CharacterView stander = simulation.get_character(kWho + 1);
    const float apart = world::get_offset(walker.feet, stander.feet).x;
    const world::Vec3 shoved = world::get_offset(here.others.starts.front(), stander.feet);
    if (walker.feet.sector == stander.feet.sector || apart < 2.0F * sim::kCharacterRadius ||
        apart > (2.0F * sim::kCharacterRadius) + 0.1F || std::hypot(shoved.x, shoved.z) > 0.01F) {
        std::println(stderr,
                     "ersatsz-simcheck: a character in the next sector did not block another: "
                     "{:.3f} m between them, and it was pushed {:.3f} m",
                     static_cast<double>(apart),
                     static_cast<double>(std::hypot(shoved.x, shoved.z)));
        good = false;
    }
    for (int tick = 0; tick < 60; ++tick) {
        simulation.step({{kWho, get_course_input(0)}});
    }
    if (world::get_offset(simulation.get_character(kWho).feet, stander.feet).x > -1.0F) {
        std::println(
            stderr,
            "ersatsz-simcheck: a character did not walk through another with collisions off");
        good = false;
    }
    return good;
}

// No id may be given twice, and unused ids must come back.
bool check_ids() {
    sim::IdAllocator all;
    sim::IdPool one;
    sim::IdPool two;
    one.add(all.allocate());
    two.add(all.allocate());
    std::set<sim::ObjectId> given;
    bool good = true;
    for (int i = 0; i < 1000; ++i) {
        good = given.insert(one.take()).second && given.insert(two.take()).second && good;
    }
    good = !given.contains({}) && good;
    // The first pool gives back its unused ids, and a new pool gets them.
    const std::vector<sim::IdRange> left = one.take_all();
    all.release(left);
    sim::IdPool again;
    again.add(all.allocate());
    good = left.size() == 1 && again.get_ranges() == left && good;
    for (int i = 0; i < 1000; ++i) {
        good = given.insert(again.take()).second && good;
    }
    // A pool with few ids left is given more before it runs out.
    const sim::IdRange rest = again.take_all().front();
    sim::IdPool low;
    low.add({.first = rest.first, .end = rest.first + 10});
    all.release({{.first = rest.first + 10, .end = rest.end}});
    all.refill(low);
    good = low.count_left() == rest.get_size() && low.get_ranges().size() == 2 && good;
    // With everything given back, the unused ids must join up into whole ranges
    // again.
    all.release(low.take_all());
    all.release(two.take_all());
    const sim::ObjectId first = sim::IdAllocator::kFirstId;
    const sim::ObjectId second = first + sim::IdAllocator::kBlockSize;
    good = *given.begin() == first &&
           all.get_free() == std::vector<sim::IdRange>{{.first = first + 2000, .end = second}} &&
           all.get_next() == second + 1000 && good;
    if (!good) {
        std::println(stderr, "ersatsz-simcheck: object ids are given out wrongly");
    }
    return good;
}

int run(std::size_t ticks) {
    assets::use_game("checks/small_game");
    const physics::Runtime runtime;
    const Setup here = make_course_setup(kCourseBase);
    const Setup far_away = make_course_setup(kCourseBase + world::get_first_cell(kFarAway));
    const Journal journal = make_reference_run(here, ticks, get_course_input);
    bool good = report("in another part of the world", compare_far_away(far_away, journal));
    good = report("going back and replaying", compare_rollback(here, journal)) && good;
    good = report("loading into a new partition", compare_from_snapshots(here, journal)) && good;
    // The snapshots above fall anywhere, so these start just before something
    // happens.
    const std::vector<std::size_t> events = find_event_ticks(journal);
    good = report("across a ball, a gate and a portal, loading into a new partition",
                  compare_across_events(here, journal, events)) &&
           good;
    good = check_placed_course(here, ticks, events.size()) && good;
    const Journal together =
        make_reference_run(make_pair_setup(kCourseBase), ticks, get_course_input);
    good = check_pair(ticks, journal, together) && good;
    const Journal met =
        make_reference_run(make_blocked_setup(kCourseBase), kMeetTicks, get_course_input);
    good = check_blocked_walk(met) && good;

    const Setup first = make_dungeon_setup(dungeon::kFirstDungeonBase);
    const Journal wander = make_reference_run(first, kWanderTicks, get_wander_input);
    good =
        report("in the first dungeon, going back and replaying", compare_rollback(first, wander)) &&
        good;
    good = report("in the first dungeon, loading into a new partition",
                  compare_from_snapshots(first, wander)) &&
           good;

    // The ground is made as the character comes near, so a repeated run must
    // get the same ground.
    const Setup land = make_land_setup();
    const Journal walk = make_reference_run(land, kLandTicks, get_land_input);
    good =
        report("across the land, going back and replaying", compare_rollback(land, walk)) && good;
    good = report("across the land, loading into a new partition",
                  compare_from_snapshots(land, walk)) &&
           good;

    sim::Hasher sum;
    for (const Journal* run : {&journal, &together, &met, &wander, &walk}) {
        for (const std::uint64_t value : run->hashes) {
            sum.add_number(value);
        }
    }
    const double across =
        std::hypot(static_cast<double>(walk.walked.x), static_cast<double>(walk.walked.z));
    std::println("ersatsz-simcheck: {} ticks along the course, into another sector {} times, {} "
                 "balls, gates and portals, {} falls; {} ticks in the first dungeon; {:.0f} m "
                 "across the land, into another sector {} times, {} falls; checksum {:016x}",
                 ticks, journal.sectors_entered, events.size(), journal.falls, kWanderTicks, across,
                 walk.sectors_entered, walk.falls, sum.get_hash());
    // The walk must cross sectors and use the ball, the gate and a portal, or it
    // checks too little.
    if (journal.sectors_entered == 0 || events.size() < 3 || journal.falls != 0) {
        std::println(stderr, "ersatsz-simcheck: the walk along the course failed");
        good = false;
    }
    if (walk.sectors_entered == 0 || walk.falls != 0 || across < 60.0) {
        std::println(stderr, "ersatsz-simcheck: the walk across the land failed");
        good = false;
    }
    good = check_ids() && good;
    good = simcheck::check_moving_objects() && good;
    good = simcheck::check_answers() && good;
    good = simcheck::check_portals() && good;
    good = simcheck::check_objects() && good;
    good = simcheck::check_decay() && good;
    good = check_standing_on_turned() && check::count_failures() == 0 && good;
    return good ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    return check::run_checks(
        [&] { return run(argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 3600); });
}
