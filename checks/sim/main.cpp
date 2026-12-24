// Checks the simulation with inputs that are fixed in advance. A course, the
// first dungeon and a stretch of land are walked, and the walk is repeated in
// other ways: far across the world, going back and replaying, and from
// snapshots. Every tick must have the same hash. The hashes make the checksum
// that `build.py check` compares with the recorded one. A bot also plays
// generated dungeons. Usage: ersatsz-simcheck [TICKS]

#include "bot/walker.h"
#include "collision_checks.h"
#include "common/check.h"
#include "dungeon/first.h"
#include "dungeon/generator.h"
#include "dungeon/room_designs.h"
#include "game/object_messages.h"
#include "land/land.h"
#include "physics/runtime.h"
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

using sim::hash_bytes;

// Characters besides the first. They get its input, or none if they stand.
struct Others {
    std::vector<world::Position> starts;
    bool stand = false;
};

struct Site {
    world::Level level;
    // Only set if the ground is not all in the level's pieces.
    sim::GroundSource ground;
    sim::PlacedSource nearby;
    Others others = {};
    sim::Rules rules = {};
};

Site make_dungeon_site(world::Cell base) {
    return {.level = dungeon::make_first_dungeon(base), .ground = {}, .nearby = {}};
}

void tell(sim::Simulation& simulation, game::PartitionMessage heard) {
    simulation.send_to_partition(heard.at, std::move(heard.name), std::move(heard.values));
}

void send_objects(sim::Simulation& simulation, const world::Level& level) {
    for (game::PartitionMessage& heard : game::make_object_messages(level)) {
        tell(simulation, std::move(heard));
    }
}

// The objects that are not players' characters.
std::vector<sim::ObjectInfo> get_other_objects(const sim::Simulation& simulation) {
    std::vector<sim::ObjectInfo> objects = simulation.get_objects();
    std::erase_if(objects, [](const sim::ObjectInfo& each) { return sim::is_character(each.id); });
    return objects;
}

std::size_t count_of(const world::Level& level, std::string_view kind) {
    return static_cast<std::size_t>(
        std::ranges::count(level.objects, kind, &world::LevelObject::kind));
}

std::size_t count_of(const sim::Snapshot& snapshot, std::string_view kind) {
    return static_cast<std::size_t>(
        std::ranges::count(snapshot.objects.objects, kind, &sim::Object::kind));
}

std::size_t count_on_ground(const sim::Snapshot& snapshot, std::string_view kind) {
    return static_cast<std::size_t>(
        std::ranges::count_if(snapshot.objects.objects, [&](const sim::Object& object) {
            return object.kind == kind && object.owner == 0;
        }));
}

std::size_t count_held_by(const sim::Snapshot& snapshot, sim::ObjectId holder) {
    return static_cast<std::size_t>(
        std::ranges::count(snapshot.objects.objects, holder, &sim::Object::owner));
}

// The first character of each run. Any others have the numbers after it.
constexpr sim::CharacterId kWho = 1;

sim::Simulation make_simulation(const Site& site) {
    sim::Simulation simulation(site.level.pieces, site.ground, site.level.portals, site.nearby,
                               game::load_kinds());
    send_objects(simulation, site.level);
    simulation.add_character(kWho, site.level.start);
    sim::CharacterId next = kWho;
    for (const world::Position& start : site.others.starts) {
        simulation.add_character(++next, start);
    }
    return simulation;
}

// Every character presses `use` for a tick, and lets it go for the next.
void use_nearest_objects(sim::Simulation& simulation) {
    sim::Inputs inputs;
    for (const sim::CharacterId who : simulation.get_characters()) {
        inputs[who] = sim::make_input({sim::kUseControl});
    }
    simulation.step(inputs);
    simulation.step({});
}

// One character presses a button for a tick, and lets it go for the next.
void push_button(sim::Simulation& simulation, sim::CharacterId who, std::string_view button) {
    simulation.step({{who, sim::make_input({button})}});
    simulation.step({});
}

// The host tells a character of a choice that its player made in a panel.
void ask(sim::Simulation& simulation, sim::CharacterId who, std::string name,
         sim::ObjectId object) {
    check::expect(
        simulation.send_request(who, std::move(name), {{"object", sim::ObjectRef{.id = object}}}),
        "a character accepts what its player asks for");
    simulation.step({});
}

sim::Inputs give_all_input(const Site& site, const sim::Input& input) {
    sim::Inputs inputs;
    inputs[kWho] = input;
    for (sim::CharacterId who = kWho + 1; who <= kWho + site.others.starts.size(); ++who) {
        inputs[who] = site.others.stand ? sim::Input{} : input;
    }
    return inputs;
}

// Makes the level appear only as the character comes near, as a placed site
// does.
Site make_placed_site(const world::Level& level) {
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
    given.portals.clear();
    return {
        .level = std::move(given),
        .ground = {},
        .nearby =
            [groups = std::move(groups), portals = level.portals, over](world::Cell low,
                                                                        world::Cell high) {
                sim::PlacedPieces placed;
                for (const Group& group : groups) {
                    if (over(low, high, group.low, group.high)) {
                        placed.groups.push_back({.id = group.id, .pieces = group.pieces});
                    }
                }
                for (const world::Portal& portal : portals) {
                    const world::Box reach = world::get_portal_bounds(portal);
                    if (over(low, high, reach.low, reach.low + reach.size)) {
                        placed.portals.push_back(portal);
                    }
                }
                return placed;
            },
    };
}

Site make_land_site() {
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

// A corridor to the east, over a sector line: a ramp up and down, a key, its
// door, a portal further along, and one back to the start.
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
    put({24, 0, 0}, {8, 2, kCourseWide}, world::Shape::Ramp, world::Side::East);
    block({32, 0, 0}, {8, 2, kCourseWide});
    put({40, 0, 0}, {8, 2, kCourseWide}, world::Shape::Ramp, world::Side::West);
    const std::int32_t middle = kCourseWide / 2;
    made.objects.push_back({
        .kind = "key",
        .position = world::make_position(base + world::Cell(70, 0, middle)),
        .values = {{"lock", 1.0}},
    });
    made.objects.push_back({
        .kind = "door",
        .position = world::make_position(base + world::Cell(90, 0, 0)),
        .values = {{"box", world::convert_to_metres({2, 6, kCourseWide})}, {"lock", 1.0}},
    });
    made.portals.push_back({
        .position = world::make_position(base + world::Cell(120, 0, middle)),
        .facing = 0,
        .to = world::make_position(base + world::Cell(128, 0, middle)),
        .quarter_turns = 0,
    });
    made.portals.push_back({
        .position = world::make_position(base + world::Cell(150, 0, middle)),
        .facing = 0,
        .to = world::make_position(base + world::Cell(6, 0, middle)),
        .quarter_turns = 0,
    });
    made.start = world::make_position(base + world::Cell(4, 0, middle));
    return made;
}

Site make_course_site(world::Cell base) {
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

Journal make_reference_run(const Site& site, std::size_t ticks, sim::Input (*inputs)(std::size_t)) {
    Journal journal;
    sim::Simulation simulation = make_simulation(site);
    world::Sector in = simulation.get_character(kWho).feet.sector;
    for (std::size_t tick = 0; tick < ticks; ++tick) {
        sim::Input input = inputs(tick);
        if (tick % 5 == 0) {
            sim::push_control(input, sim::kUseControl);
        }
        journal.inputs.push_back(input);
        journal.snapshots.push_back(simulation.save());
        simulation.step(give_all_input(site, input), site.rules);
        journal.hashes.push_back(simulation.hash());
        count_sector(journal, in, simulation);
    }
    journal.falls = simulation.count_falls(kWho);
    journal.walked = world::get_offset(site.level.start, simulation.get_character(kWho).feet);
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

Mismatches compare_far_away(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    sim::Simulation simulation = make_simulation(site);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        simulation.step(give_all_input(site, journal.inputs.at(tick)), site.rules);
        compare(mismatches, simulation, journal, tick);
    }
    return mismatches;
}

Mismatches compare_rollback(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    sim::Simulation simulation = make_simulation(site);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        simulation.step(give_all_input(site, journal.inputs.at(tick)), site.rules);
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
            simulation.step(give_all_input(site, journal.inputs.at(replayed)), site.rules);
            compare(mismatches, simulation, journal, replayed);
        }
    }
    return mismatches;
}

Mismatches compare_from_snapshots(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    for (std::size_t from = kNewSimulationEvery; from < journal.inputs.size();
         from += kNewSimulationEvery) {
        sim::Simulation simulation = make_simulation(site);
        if (!simulation.restore(journal.snapshots.at(from))) {
            mismatches.count += 1;
            continue;
        }
        const std::size_t until = std::min(from + kNewSimulationTicks, journal.inputs.size());
        for (std::size_t tick = from; tick < until; ++tick) {
            simulation.step(give_all_input(site, journal.inputs.at(tick)), site.rules);
            compare(mismatches, simulation, journal, tick);
        }
    }
    return mismatches;
}

// The number of portals that a character has gone through.
double count_portals_used(const sim::Snapshot& snapshot, sim::ObjectId who) {
    const auto found = std::ranges::find(snapshot.objects.objects, who, &sim::Object::id);
    const sim::Value* used = found != snapshot.objects.objects.end()
                                 ? sim::find_value(found->values, sim::kPortalsUsed)
                                 : nullptr;
    const double* count = used != nullptr ? std::get_if<double>(used) : nullptr;
    return count != nullptr ? *count : 0.0;
}

// The ticks on which a key was taken, a door opened or a portal used.
std::vector<std::size_t> find_event_ticks(const Journal& journal) {
    std::vector<std::size_t> ticks;
    for (std::size_t tick = 0; tick + 1 < journal.snapshots.size(); ++tick) {
        const sim::Snapshot& was = journal.snapshots.at(tick);
        const sim::Snapshot& is = journal.snapshots.at(tick + 1);
        const sim::Snapshot::Character& before = was.characters.front();
        const sim::Snapshot::Character& after = is.characters.front();
        if (count_held_by(was, before.id) != count_held_by(is, after.id) ||
            count_of(was, "door") != count_of(is, "door") ||
            count_portals_used(was, before.id) != count_portals_used(is, after.id)) {
            ticks.push_back(tick);
        }
    }
    return ticks;
}

// Starts from a snapshot a second before each event, and runs to a second after
// it.
Mismatches compare_across_events(const Site& site, const Journal& journal,
                                 const std::vector<std::size_t>& ticks) {
    constexpr std::size_t kEitherSide = 60;
    Mismatches mismatches;
    for (const std::size_t event : ticks) {
        const std::size_t from = event > kEitherSide ? event - kEitherSide : 0;
        sim::Simulation simulation = make_simulation(site);
        if (!simulation.restore(journal.snapshots.at(from))) {
            mismatches.count += 1;
            continue;
        }
        const std::size_t until = std::min(event + kEitherSide, journal.inputs.size());
        for (std::size_t tick = from; tick < until; ++tick) {
            simulation.step(give_all_input(site, journal.inputs.at(tick)), site.rules);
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
        sim::Simulation simulation({slab}, {}, {}, {}, game::load_kinds());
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

// The number of generated dungeons, and the time for the bot to finish one and
// to try to climb a drop.
constexpr std::uint64_t kMadeDungeons = 16;
constexpr std::uint64_t kOtherShapes = 4;
constexpr std::size_t kMadeTicks = std::size_t{60} * 60 * 10;
constexpr std::size_t kClimbTicks = std::size_t{60} * 10;

struct Walked {
    // True if it reached the last place in time, without falling out of the
    // world.
    bool round = false;
    std::uint32_t portals = 0;
    std::size_t doors = 0;
};

Walked walk(const world::Level& dungeon, const world::Position& start,
            const std::vector<world::Position>& places, std::size_t ticks) {
    sim::Simulation simulation(dungeon.pieces, {}, dungeon.portals, {}, game::load_kinds());
    send_objects(simulation, dungeon);
    simulation.add_character(kWho, start);
    bot::Walker walker(places);
    for (std::size_t tick = 0; tick < ticks && walker.count_places_reached() < places.size();
         ++tick) {
        simulation.step({{kWho, walker.choose_input(simulation, kWho)}});
    }
    return {
        .round =
            walker.count_places_reached() >= places.size() && simulation.count_falls(kWho) == 0,
        .portals = simulation.count_portals_used(kWho),
        .doors = count_of(dungeon, "door") - count_of(simulation.save(), "door"),
    };
}

// The bot must be able to finish the dungeon, and unable to climb a drop or
// pass a door without its key.
bool check_playing(const dungeon::GeneratedDungeon& made, const char* what, std::uint64_t seed,
                   std::size_t& drops, std::size_t& doors) {
    bool good = true;
    const world::Level& dungeon = made.level;
    const Walked round = walk(dungeon, dungeon.start, dungeon.circuit, kMadeTicks);
    if (!round.round || round.portals != 1 || round.doors != count_of(dungeon, "door")) {
        std::println(stderr,
                     "ersatsz-simcheck: the bot did not finish the {} generated from seed {}", what,
                     seed);
        good = false;
    }
    for (const std::array<world::Position, 2>& drop : made.drops) {
        drops += 1;
        if (walk(dungeon, drop.at(1), {drop.at(1), drop.at(0)}, kClimbTicks).round) {
            std::println(
                stderr, "ersatsz-simcheck: the bot climbed a drop in the {} generated from seed {}",
                what, seed);
            good = false;
        }
    }
    for (const std::array<world::Position, 2>& door : made.doors) {
        doors += 1;
        if (walk(dungeon, door.at(0), {door.at(0), door.at(1)}, kClimbTicks).round) {
            std::println(stderr,
                         "ersatsz-simcheck: the bot got through a door without its key in the {} "
                         "generated from seed {}",
                         what, seed);
            good = false;
        }
    }
    return good;
}

// Walks every path of each room design, out and back.
bool check_room_designs() {
    bool good = true;
    const std::vector<world::Level> trials =
        dungeon::make_design_test_levels(dungeon::kFirstDungeonBase);
    for (const auto& [trial, design] : std::views::zip(trials, dungeon::get_room_designs())) {
        if (!walk(trial, trial.start, trial.circuit, kMadeTicks).round) {
            std::println(stderr, "ersatsz-simcheck: the bot did not finish the room design {}",
                         design.name);
            good = false;
        }
    }
    return good;
}

bool check_made_dungeons() {
    bool good = check_room_designs();
    std::size_t drops = 0;
    std::size_t doors = 0;
    for (std::uint64_t seed = 1; seed <= kMadeDungeons; ++seed) {
        good = check_playing(dungeon::generate_dungeon(
                                 seed, dungeon::make_default_envelope(dungeon::kFirstDungeonBase)),
                             "dungeon", seed, drops, doors) &&
               good;
    }
    const world::Box shaft = {
        .low = dungeon::kFirstDungeonBase,
        .size = {2 * dungeon::kColumnCells, 16 * dungeon::kFloorCells, 2 * dungeon::kColumnCells},
    };
    const world::Box gallery = {
        .low = dungeon::kFirstDungeonBase,
        .size = {8 * dungeon::kColumnCells, 5 * dungeon::kFloorCells, 2 * dungeon::kColumnCells},
    };
    for (std::uint64_t seed = 1; seed <= kOtherShapes; ++seed) {
        good = check_playing(dungeon::generate_dungeon(seed, shaft), "shaft", seed, drops, doors) &&
               good;
        good = check_playing(dungeon::generate_dungeon(seed, gallery), "gallery", seed, drops,
                             doors) &&
               good;
    }
    std::println("ersatsz-simcheck: {} room designs, {} generated dungeons with {} drops and {} "
                 "locked doors",
                 dungeon::get_room_designs().size(), kMadeDungeons + (2 * kOtherShapes), drops,
                 doors);
    return good;
}

// The physics bodies differ from those of the course given at the start, so the
// hashes do too, but the same events must happen.
bool check_placed_course(const Site& given, std::size_t ticks, std::size_t events) {
    const Site placed = make_placed_site(given.level);
    const Journal near = make_reference_run(placed, ticks, get_course_input);
    bool good = report("placed, going back and replaying", compare_rollback(placed, near));
    good = report("placed, loading into a new partition", compare_from_snapshots(placed, near)) &&
           good;
    const std::vector<std::size_t> near_events = find_event_ticks(near);
    good = report("placed, across a key, a door and a portal, loading into a new partition",
                  compare_across_events(placed, near, near_events)) &&
           good;
    if (near.falls != 0 || near_events.size() != events) {
        std::println(stderr, "ersatsz-simcheck: the walk along the placed course differs from the "
                             "walk along the course given at the start");
        good = false;
    }
    return good;
}

// The second character walks 2 m south of the first, clear of the key and the
// portals.
Site make_pair_site(world::Cell base) {
    Site site = make_course_site(base);
    site.others.starts.push_back(world::add_offset(site.level.start, {0.0F, 0.0F, 2.0F}));
    return site;
}

// The first must walk exactly as it did alone, and the second must pass the
// door that the first opened.
bool check_pair(std::size_t ticks, const Journal& alone, const Journal& together) {
    const Site here = make_pair_site(kCourseBase);
    bool good = report(
        "two together, in another part of the world",
        compare_far_away(make_pair_site(kCourseBase + world::get_first_cell(kFarAway)), together));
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
    const world::Position& door = here.level.objects.back().position;
    sim::Simulation simulation = make_simulation(here);
    if (!simulation.restore(end)) {
        return false;
    }
    const float past_door = world::get_offset(door, simulation.get_character(kWho + 1).feet).x;
    if (count_of(end, "door") != 0 || count_on_ground(end, "key") != 0 ||
        count_held_by(end, second.id) != 0 || count_portals_used(end, second.id) != 0.0 ||
        past_door < 20.0F) {
        std::println(stderr, "ersatsz-simcheck: a door that one character opened is still closed "
                             "to another without the key");
        good = false;
    }
    return good;
}

constexpr std::size_t kMeetTicks = 480;
// The second character stands in the first one's way, 0.3 m into the next
// sector.
Site make_blocked_site(world::Cell base) {
    Site site = make_course_site(base);
    const world::Cell line(4096 - kCourseBase.x, 0, kCourseWide / 2);
    site.others.starts.push_back(
        world::add_offset(world::make_position(base + line), {0.3F, 0.0F, 0.0F}));
    site.others.stand = true;
    site.rules.characters_collide = true;
    return site;
}

// The first must stop without pushing the other, and walk through once
// characters do not collide.
bool check_blocked_walk(const Journal& met) {
    const Site here = make_blocked_site(kCourseBase);
    bool good = report(
        "two meeting, in another part of the world",
        compare_far_away(make_blocked_site(kCourseBase + world::get_first_cell(kFarAway)), met));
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
    good = !given.contains(0) && good;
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

std::vector<sim::ObjectInfo> find_baddies(const sim::Simulation& simulation) {
    std::vector<sim::ObjectInfo> baddies = simulation.get_objects();
    std::erase_if(baddies, [](const sim::ObjectInfo& object) { return object.kind != "baddie"; });
    return baddies;
}

// A baddie 10 m away must come up to a character without pushing it, and go
// when it is landed on.
bool check_baddie() {
    constexpr int kTicks = 360;
    constexpr int kMidway = 150;
    const world::Cell base(4096 - 12, 40, -2000);
    const std::vector<world::Piece> floor = {
        world::make_grid_piece(world::Shape::Box,
                               {.low = base + world::Cell(0, -2, 0), .size = {40, 2, 20}},
                               world::Surface::Stone, world::Side::East),
    };
    const world::Position start = world::make_position(base + world::Cell(4, 0, 10));
    const world::Position lair = world::make_position(base + world::Cell(24, 0, 10));
    const sim::Rules rules = {.characters_collide = true};
    sim::Simulation simulation(floor, {}, {}, {}, game::load_kinds());
    tell(simulation, game::make_object_message("baddie", lair, {{"walks", true}}));
    simulation.add_character(kWho, start);
    sim::Snapshot midway;
    for (int tick = 0; tick < kTicks; ++tick) {
        if (tick == kMidway) {
            midway = simulation.save();
        }
        simulation.step({}, rules);
    }
    const std::vector<sim::ObjectInfo> came = find_baddies(simulation);
    if (came.size() != 1) {
        std::println(stderr, "ersatsz-simcheck: the placed baddie does not exist");
        return false;
    }
    const world::Vec3 off =
        world::get_offset(came.front().position, simulation.get_character(kWho).feet);
    const world::Vec3 shoved = world::get_offset(start, simulation.get_character(kWho).feet);
    bool good = true;
    if (std::hypot(off.x, off.z) > 1.5F || std::hypot(off.x, off.z) < 0.6F ||
        std::hypot(shoved.x, shoved.z) > 0.01F) {
        std::println(stderr,
                     "ersatsz-simcheck: a baddie did not walk up to a character and stop: it is "
                     "{:.2f} m away, and the character moved {:.2f} m",
                     static_cast<double>(std::hypot(off.x, off.z)),
                     static_cast<double>(std::hypot(shoved.x, shoved.z)));
        good = false;
    }
    sim::Simulation again(floor, {}, {}, {}, game::load_kinds());
    if (!again.restore(midway)) {
        return false;
    }
    for (int tick = kMidway; tick < kTicks; ++tick) {
        again.step({}, rules);
    }
    if (again.hash() != simulation.hash()) {
        std::println(stderr,
                     "ersatsz-simcheck: a baddie moves differently after loading a snapshot");
        good = false;
    }
    // Beside it first, close enough to brush past, and then on its head.
    float height = 0.0F;
    const auto drop = [&](float east) {
        static_cast<void>(simulation.remove_character(kWho));
        const world::Position lands = find_baddies(simulation).front().position;
        simulation.add_character(kWho, world::add_offset(lands, {east, 3.0F, 0.0F}));
        for (int tick = 0; tick < 60 && !find_baddies(simulation).empty(); ++tick) {
            simulation.step({}, rules);
            height = world::get_offset(lands, simulation.get_character(kWho).feet).y;
        }
        return find_baddies(simulation).empty();
    };
    constexpr float kHead = 2.0F * (sim::kCharacterHalfHeight + sim::kCharacterRadius);
    if (drop(0.75F) || !drop(0.0F) || std::abs(height - kHead) > 0.1F) {
        std::println(stderr,
                     "ersatsz-simcheck: a baddie must disappear when a character touches the top "
                     "of its head, and only then; the feet were {:.2f} m up",
                     static_cast<double>(height));
        good = false;
    }
    return good;
}

// Objects leave the simulation when no character is near, and must come back
// the same.
bool check_resting_columns(const std::vector<world::Piece>& floor, const world::Position& at) {
    const world::Position far = world::add_offset(at, {4.0F * world::kSectorSize, 0.0F, 0.0F});
    sim::Simulation simulation(floor, {}, {}, {}, game::load_kinds());
    tell(simulation, game::make_object_message("key", at, {{"lock", 7.0}}));
    simulation.add_character(kWho, world::add_offset(at, {3.0F, 0.0F, 0.0F}));
    const auto put_at = [&](sim::Simulation& which, const world::Position& where) {
        static_cast<void>(which.remove_character(kWho));
        which.add_character(kWho, where);
        which.step({});
        which.step({});
    };
    simulation.step({});
    simulation.step({});
    const std::vector<sim::ObjectInfo> near = get_other_objects(simulation);
    const std::vector<sim::ColumnContents> columns = simulation.get_column_contents();
    put_at(simulation, far);
    const bool rests = get_other_objects(simulation).empty();
    // A simulation with no storage only gets the key back if it is given the
    // column.
    sim::Simulation following(floor, {}, {}, {}, game::load_kinds());
    following.set_storage(sim::get_empty_storage());
    const bool followed =
        following.restore(simulation.save()) && following.hash() == simulation.hash();
    put_at(simulation, world::add_offset(at, {3.0F, 0.0F, 0.0F}));
    const std::vector<sim::ObjectInfo> back = get_other_objects(simulation);
    put_at(following, world::add_offset(at, {3.0F, 0.0F, 0.0F}));
    const bool without = get_other_objects(following).empty();
    put_at(following, far);
    static_cast<void>(following.remove_character(kWho));
    following.add_character(kWho, world::add_offset(at, {3.0F, 0.0F, 0.0F}));
    for (const sim::ColumnContents& column : columns) {
        following.load_column(column);
    }
    following.step({});
    following.step({});
    const bool given = get_other_objects(following).size() == 1 &&
                       get_other_objects(following).front().kind == "key";
    if (near.size() != 1 || columns.size() != 1 || !rests || back.size() != 1 ||
        back.front().id != near.front().id || back.front().kind != "key" || !followed || !without ||
        !given) {
        std::println(
            stderr,
            "ersatsz-simcheck: a column does not go to rest with nobody near, or does not wake up "
            "the same: {} near, at rest {}, {} back, followed {}, without {}, given {}",
            near.size(), rests ? 1 : 0, back.size(), followed ? 1 : 0, without ? 1 : 0,
            given ? 1 : 0);
        return false;
    }
    return true;
}

// An object must have one owner, and go in and out of the simulation with it.
bool check_ownership() {
    const world::Cell base(4096 - 12, 40, -1900);
    const std::vector<world::Piece> floor = {
        world::make_grid_piece(world::Shape::Box,
                               {.low = base + world::Cell(0, -2, 0), .size = {40, 2, 20}},
                               world::Surface::Stone, world::Side::East),
    };
    const world::Position at = world::make_position(base + world::Cell(4, 0, 10));
    constexpr sim::CharacterId kOther = kWho + 1;
    sim::Simulation simulation(floor, {}, {}, {}, game::load_kinds());
    tell(simulation, game::make_object_message("key", at, {{"lock", 7.0}}));
    simulation.add_character(kWho, at);
    simulation.add_character(kOther, at);
    const auto steps = [&](int ticks) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation.step({});
        }
    };
    const auto keys = [&] { return count_of(simulation.save(), "key"); };
    bool good = true;
    const auto expect = [&](bool held, const char* what) {
        if (!held) {
            std::println(stderr, "ersatsz-simcheck: {}", what);
            good = false;
        }
    };
    steps(4);
    expect(count_on_ground(simulation.save(), "key") == 1,
           "a character took a key without using it");
    use_nearest_objects(simulation);
    expect(
        keys() == 1 && simulation.get_held_objects(kWho).size() == 1 &&
            simulation.get_held_objects(kOther).empty(),
        "two characters used one key in the same tick, and the first is not the only one with it");
    // The key leaves with the character.
    sim::CharacterObjects left = simulation.remove_character(kWho);
    std::vector<sim::Object>& held = left.held_objects;
    steps(4);
    sim::Simulation again(floor, {}, {}, {}, game::load_kinds());
    expect(left.character.id == kWho && left.character.kind == sim::kCharacterKind &&
               held.size() == 1 && held.front().kind == "key" && held.front().owner == kWho &&
               keys() == 0 && simulation.get_held_objects(kOther).empty() &&
               again.restore(simulation.save()) && again.hash() == simulation.hash(),
           "the objects a character holds did not leave the simulation with it");
    // Another's object and a duplicate must both be ignored.
    sim::Object others = held.front();
    others.id += 1;
    others.owner = kOther;
    held.push_back(others);
    held.push_back(held.front());
    simulation.add_character(left);
    steps(2);
    expect(keys() == 1 && simulation.get_held_objects(kWho).size() == 1 &&
               simulation.get_held_objects(kOther).empty(),
           "a character that came back does not hold exactly what it held");
    simulation.put_object(simulation.get_held_objects(kWho).front().id,
                          world::add_offset(at, {12.0F, 0.0F, 0.0F}));
    steps(2);
    expect(count_on_ground(simulation.save(), "key") == 1,
           "an object put on the ground does not exist");
    static_cast<void>(simulation.remove_character(kOther));
    simulation.add_character(kOther, world::add_offset(at, {12.0F, 0.0F, 0.0F}));
    steps(2);
    use_nearest_objects(simulation);
    expect(keys() == 1 && simulation.get_held_objects(kOther).size() == 1 &&
               simulation.get_held_objects(kWho).empty(),
           "a character used a key on the ground and did not get it");
    expect(simulation.remove_character(kWho).held_objects.empty() && keys() == 1,
           "a character that held nothing took an object with it");
    static_cast<void>(simulation.remove_character(kOther));
    expect(keys() == 0 && !simulation.has_character(kOther),
           "an object held by a character is still there after the character left");
    return simcheck::check_competing_turns(floor, at) &&
           simcheck::check_character_object(floor, at) && simcheck::check_swing(floor, at) &&
           simcheck::check_any_input(floor, at) && simcheck::check_collisions(floor, at) &&
           check_resting_columns(floor, at) && good;
}

bool check_putting_down() {
    const world::Cell base(600, 40, -1700);
    const std::vector<world::Piece> floor = {
        world::make_grid_piece(world::Shape::Box,
                               {.low = base + world::Cell(0, -2, 0), .size = {20, 2, 20}},
                               world::Surface::Stone, world::Side::East),
    };
    const world::Position at = world::make_position(base + world::Cell(10, 0, 10));
    constexpr sim::CharacterId kOther = kWho + 1;
    sim::Simulation simulation(floor, {}, {}, {}, game::load_kinds());
    tell(simulation, game::make_object_message("key", at, {{"lock", 4.0}}));
    simulation.add_character(kWho, at);
    // Both face east, so the key is in front of the other one.
    simulation.add_character(kOther, world::add_offset(at, {-1.2F, 0.0F, 0.0F}));
    simulation.step({});
    simulation.step({});
    bool good = true;
    const auto expect = [&](bool held, const char* what) {
        if (!held) {
            std::println(stderr, "ersatsz-simcheck: {}", what);
            good = false;
        }
    };
    const sim::ObjectId key = simulation.find_usable_object(kWho).value_or(0);
    const auto seen = [&] {
        const std::vector<sim::ObjectInfo> all = simulation.get_objects();
        const auto found = std::ranges::find(all, key, &sim::ObjectInfo::id);
        return found != all.end() ? *found : sim::ObjectInfo{};
    };
    // True if the key is on the floor, `far` metres in front of `by`.
    const auto lies_before = [&](const sim::CharacterView& by, float far) {
        const world::Vec3 off = world::get_offset(by.feet, seen().position);
        const float over = world::get_offset(at, seen().position).y;
        return seen().id == key && seen().owner == 0 && std::abs(over) < 0.05F &&
               std::hypot(off.x - (by.facing.x * far), off.z - (by.facing.z * far)) < 0.01F;
    };
    push_button(simulation, kOther, sim::kUseControl);
    ask(simulation, kWho, "drop", key);
    expect(key != 0 && seen().owner == kOther,
           "a character put down an object that another one holds");
    const sim::CharacterView stood = simulation.get_character(kOther);
    ask(simulation, kOther, "drop", key);
    const sim::Value* lock = simulation.get_value(key, "lock");
    expect(lies_before(stood, 0.8F) && lock != nullptr && std::get_if<double>(lock) != nullptr &&
               *std::get_if<double>(lock) == 4.0,
           "an object put down is not in front of the character, or has changed");
    push_button(simulation, kOther, sim::kUseControl);
    expect(seen().owner == kOther, "an object put down cannot be picked up again");
    const auto put = [&](world::Vec3 off) {
        sim::CharacterObjects moved = simulation.remove_character(kOther);
        moved.character.position = world::add_offset(at, off);
        simulation.add_character(std::move(moved));
        const sim::CharacterView from = simulation.get_character(kOther);
        ask(simulation, kOther, "drop", key);
        return from;
    };
    // Past the edge of the floor, over nothing.
    static_cast<void>(put({60.0F, 0.0F, 0.0F}));
    expect(seen().owner == kOther, "an object was put down where there is no ground");
    const sim::CharacterView up = put({2.0F, 5.0F, 0.0F});
    expect(lies_before(up, 0.8F), "an object put down in the air is not on the ground below");
    // From just inside the floor's edge, which is five metres from its middle.
    const world::Vec3 out = simulation.get_character(kOther).facing;
    sim::CharacterObjects moved = simulation.remove_character(kOther);
    moved.character.position = world::add_offset(seen().position, {0.0F, 0.0F, 0.5F});
    simulation.add_character(std::move(moved));
    push_button(simulation, kOther, sim::kUseControl);
    const sim::CharacterView edge = put(out * 4.8F);
    expect(lies_before(edge, 0.0F), "an object put down at an edge fell over it");
    return good;
}

bool check_using() {
    const world::Cell base(600, 40, -1800);
    const std::vector<world::Piece> floor = {
        world::make_grid_piece(world::Shape::Box,
                               {.low = base + world::Cell(0, -2, 0), .size = {40, 2, 20}},
                               world::Surface::Stone, world::Side::East),
    };
    const world::Position at = world::make_position(base + world::Cell(10, 0, 10));
    constexpr sim::CharacterId kOther = kWho + 1;
    sim::Simulation simulation(floor, {}, {}, {}, game::load_kinds());
    const auto lay = [&](std::string_view kind, double lock, float east) {
        sim::Values carrying = {{"lock", lock}};
        if (kind == "door") {
            sim::set_value(carrying, "box", world::Vec3(1.0F, 3.0F, 1.0F));
        }
        tell(simulation,
             game::make_object_message(std::string(kind), world::add_offset(at, {east, 0.0F, 0.0F}),
                                       std::move(carrying)));
    };
    const auto lock_of = [&](std::optional<sim::ObjectId> id) {
        const sim::Value* lock = id ? simulation.get_value(*id, "lock") : nullptr;
        const double* number = lock != nullptr ? std::get_if<double>(lock) : nullptr;
        return number != nullptr ? *number : -1.0;
    };
    const auto put = [&](float east) {
        sim::CharacterObjects moved = simulation.remove_character(kWho);
        moved.character.position = world::add_offset(at, {east, 0.0F, 0.0F});
        simulation.add_character(std::move(moved));
        simulation.step({});
        simulation.step({});
    };
    const auto doors = [&] { return count_of(simulation.save(), "door"); };
    bool good = true;
    const auto expect = [&](bool held, const char* what) {
        if (!held) {
            std::println(stderr, "ersatsz-simcheck: {}", what);
            good = false;
        }
    };
    // Two keys within reach and one too far, and two doors further on.
    lay("key", 1.0, -1.0F);
    lay("key", 2.0, 1.2F);
    lay("key", 3.0, 6.0F);
    lay("door", 1.0, 9.0F);
    lay("door", 2.0, 12.0F);
    simulation.add_character(kWho, at);
    simulation.add_character(kOther, world::add_offset(at, {9.0F, 0.0F, -1.0F}));
    const auto face = [&](float east) {
        simulation.step({{kWho, sim::make_push_input(east, 0.0F)}});
        simulation.step({});
    };
    face(1.0F);
    std::map<double, sim::ObjectId> keys;
    std::map<double, sim::ObjectId> shut;
    for (const sim::ObjectInfo& object : get_other_objects(simulation)) {
        (object.kind == "key" ? keys : shut)[lock_of(object.id)] = object.id;
    }
    expect(simulation.get_character(kWho).facing.x > 0.9F &&
               simulation.find_usable_object(kWho) == keys[2.0] &&
               simulation.find_usable_object(kOther) == shut[1.0],
           "the object in front of a character is not the one it would use");
    // The other character is at the first door, without a key.
    push_button(simulation, kWho, sim::kUseControl);
    push_button(simulation, kOther, sim::kUseControl);
    expect(simulation.get_held_objects(kWho).size() == 1 && doors() == 2,
           "a character did not take the key in front of it, or a door opened without a key");
    face(-1.0F);
    push_button(simulation, kWho, sim::kUseControl);
    expect(simulation.get_held_objects(kWho).size() == 2 &&
               count_on_ground(simulation.save(), "key") == 1,
           "a character used the two keys in its reach and does not hold both");
    // A player may ask about any object, so the script must check it.
    ask(simulation, kOther, "use", keys[1.0]);
    expect(simulation.get_held_objects(kWho).size() == 2 &&
               simulation.get_held_objects(kOther).empty() && doors() == 2,
           "a character used an object that another one holds");
    put(8.5F);
    face(1.0F);
    ask(simulation, kWho, "use", keys[2.0]);
    expect(simulation.get_held_objects(kWho).size() == 2 && doors() == 2,
           "a door opened with the wrong key");
    ask(simulation, kWho, "use", keys[1.0]);
    expect(simulation.get_held_objects(kWho).size() == 1 && doors() == 1,
           "a door used with its key did not disappear together with the key");
    // With no key named, a door uses the right one if the character has it.
    put(11.5F);
    push_button(simulation, kWho, sim::kUseControl);
    expect(simulation.get_held_objects(kWho).empty() && doors() == 0,
           "a door used by a character that holds its key did not disappear together with the key");
    // Two inputs merged into one tick, and a predicted input.
    const sim::Input pushed = sim::make_push_input(1.0F, 0.0F);
    const sim::Input both = sim::merge_inputs(sim::make_input({sim::kUseControl}), pushed);
    expect(sim::find_control(both, sim::kUseControl) != nullptr &&
               sim::get_control(both, sim::kMoveControl).x == 1.0F &&
               sim::merge_inputs(pushed, sim::Input{}) == pushed &&
               sim::predict_input(both) == both,
           "a short press is lost when two inputs are merged, or a held control is let go by a "
           "prediction");
    return check_putting_down() && good;
}

// A key only opens doors of its own site, and an object of a site is not laid
// twice.
bool check_site_objects() {
    const world::Cell base(600, 40, -1900);
    const std::vector<world::Piece> floor = {
        world::make_grid_piece(world::Shape::Box,
                               {.low = base + world::Cell(0, -2, 0), .size = {40, 2, 20}},
                               world::Surface::Stone, world::Side::East),
    };
    const world::Position at = world::make_position(base + world::Cell(4, 0, 10));
    sim::Simulation simulation(floor, {}, {}, {}, game::load_kinds());
    const auto lay = [&](std::string_view kind, double site, double index, float east) {
        sim::Values carrying = {{"lock", 0.0}, {"index", index}, {"site", site}};
        if (kind == "door") {
            sim::set_value(carrying, "box", world::Vec3(1.0F, 3.0F, 1.0F));
        }
        tell(simulation,
             game::make_object_message(std::string(kind), world::add_offset(at, {east, 0.0F, 0.0F}),
                                       std::move(carrying)));
    };
    const auto steps = [&](int ticks) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation.step({});
        }
    };
    const auto count = [&](std::string_view kind) { return count_of(simulation.save(), kind); };
    bool good = true;
    const auto expect = [&](bool held, const char* what) {
        if (!held) {
            std::println(stderr, "ersatsz-simcheck: {}", what);
            good = false;
        }
    };
    lay("key", 1.0, 0.0, 0.0F);
    simulation.add_character(kWho, at);
    steps(4);
    use_nearest_objects(simulation);
    lay("door", 2.0, 1.0, 0.5F);
    steps(2);
    use_nearest_objects(simulation);
    expect(simulation.get_held_objects(kWho).size() == 1 && count("door") == 1,
           "a site's key opened another site's door");
    lay("door", 1.0, 1.0, 10.0F);
    lay("door", 1.0, 1.0, 10.0F);
    steps(2);
    lay("door", 1.0, 1.0, 10.0F);
    steps(2);
    expect(count("door") == 2, "an object of a site was placed twice");
    // Removed and laid again in one tick.
    simulation.send_to_partition(at, "remove_site_objects", {{"site", 1.0}});
    lay("door", 1.0, 1.0, 12.0F);
    steps(2);
    expect(count("door") == 2,
           "a site placed again does not have its new objects instead of the old ones");
    simulation.send_to_partition(at, "remove_site_objects", {{"site", 1.0}});
    steps(2);
    expect(count("door") == 1 && simulation.get_held_objects(kWho).size() == 1,
           "removing a site did not remove exactly the objects on its ground");
    // The other site's door would be the nearest.
    simulation.send_to_partition(at, "remove_site_objects", {{"site", 2.0}});
    lay("door", 1.0, 1.0, 0.5F);
    steps(4);
    use_nearest_objects(simulation);
    expect(count("door") == 0, "a site's key did not open its own door");
    return good;
}

int run(std::size_t ticks) {
    const physics::Runtime runtime;
    const Site here = make_course_site(kCourseBase);
    const Site far_away = make_course_site(kCourseBase + world::get_first_cell(kFarAway));
    const Journal journal = make_reference_run(here, ticks, get_course_input);
    bool good = report("in another part of the world", compare_far_away(far_away, journal));
    good = report("going back and replaying", compare_rollback(here, journal)) && good;
    good = report("loading into a new partition", compare_from_snapshots(here, journal)) && good;
    // The snapshots above fall anywhere, so these start just before something
    // happens.
    const std::vector<std::size_t> events = find_event_ticks(journal);
    good = report("across a key, a door and a portal, loading into a new partition",
                  compare_across_events(here, journal, events)) &&
           good;
    good = check_placed_course(here, ticks, events.size()) && good;
    const Journal together =
        make_reference_run(make_pair_site(kCourseBase), ticks, get_course_input);
    good = check_pair(ticks, journal, together) && good;
    const Journal met =
        make_reference_run(make_blocked_site(kCourseBase), kMeetTicks, get_course_input);
    good = check_blocked_walk(met) && good;

    const Site first = make_dungeon_site(dungeon::kFirstDungeonBase);
    const Journal wander = make_reference_run(first, kWanderTicks, get_wander_input);
    good =
        report("in the first dungeon, going back and replaying", compare_rollback(first, wander)) &&
        good;
    good = report("in the first dungeon, loading into a new partition",
                  compare_from_snapshots(first, wander)) &&
           good;

    // The ground is made as the character comes near, so a repeated run must
    // get the same ground.
    const Site land = make_land_site();
    const Journal walk = make_reference_run(land, kLandTicks, get_land_input);
    good =
        report("across the land, going back and replaying", compare_rollback(land, walk)) && good;
    good = report("across the land, loading into a new partition",
                  compare_from_snapshots(land, walk)) &&
           good;

    std::uint64_t sum = sim::kHashStart;
    for (const Journal* run : {&journal, &together, &met, &wander, &walk}) {
        for (const std::uint64_t value : run->hashes) {
            sum = hash_bytes(sum, value, 8);
        }
    }
    const double across =
        std::hypot(static_cast<double>(walk.walked.x), static_cast<double>(walk.walked.z));
    std::println("ersatsz-simcheck: {} ticks along the course, into another sector {} times, {} "
                 "keys, doors and portals, {} falls; {} ticks in the first dungeon; {:.0f} m "
                 "across the land, into another sector {} times, {} falls; checksum {:016x}",
                 ticks, journal.sectors_entered, events.size(), journal.falls, kWanderTicks, across,
                 walk.sectors_entered, walk.falls, sum);
    // The walk must cross sectors and use the key, the door and a portal, or it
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
    good = check_baddie() && good;
    good = check_ownership() && good;
    good = check_using() && good;
    good = check_site_objects() && good;
    good = check_standing_on_turned() && good;
    good = check_made_dungeons() && check::count_failures() == 0 && good;
    return good ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    return check::run_checks(
        [&] { return run(argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 3600); });
}
