// Checks the simulation, on runs whose inputs are fixed in advance, so that
// what they do does not hang on how a bot finds its way.
//
//   ersatsz-simcheck [TICKS]
//
// A course made here, a floor with walls, a ramp, a key, its door and a
// portal back to the start, is walked along for TICKS ticks, and the run is
// repeated other ways, comparing a hash of the whole state after every tick:
//
//   1. The reference run. Its hashes, and those of a wander about the first
//      dungeon and a walk across made-up land, make the checksum that
//      `build.py check` compares with the recorded one, so every machine and
//      configuration has to agree on it.
//   2. The same course built a long way off across the world. A partition
//      measures from its own origin, so every hash must match.
//   3. A run that keeps going back eight ticks and replaying them, as a client
//      does when a late input arrives.
//   4. Snapshots loaded into brand new partitions and stepped on from there,
//      as when a game is loaded or a server sends a region; and from a
//      second before each key picked up, door opened and portal gone
//      through, stepped across it.
//   5. The course as if it had been placed in the world, there only as the
//      character comes near, gone back over and loaded from snapshots.
//   6. The course with a second character beside the first, asked for the
//      same but off the line the key is on: the first has to go exactly as
//      it did alone, and the second, which holds no key, go through the
//      door the first has opened, which is open to everyone. That run is
//      made far off, gone back over and loaded from snapshots as well.
//   7. The course with a second character standing in the way just over
//      the line into the next sector, and characters solid to each other:
//      the first is stopped by it from the sector before, and does not
//      shove it; and goes through it once they are solid no longer. Made
//      far off, gone back over and loaded from snapshots as well.
//
// The wander and the walk are gone back over and loaded from snapshots too.
//
// Dungeons that are made by rule are played as well, a few of them, in
// envelopes of three shapes: the bot has to take every way of each, opening
// every door, and come out by its way out, a portal; and it must not be able
// to get back up any drop or through any door without its key, since the
// plan of a dungeon counts on those. Before that, the bot follows every path
// of each room piece by itself, out and back.

#include "bot/walker.h"
#include "dungeon/first.h"
#include "dungeon/generator.h"
#include "dungeon/room_designs.h"
#include "game/object_messages.h"
#include "land/land.h"
#include "physics/runtime.h"
#include "sim/hash.h"
#include "sim/ids.h"
#include "sim/sim.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t kRollbackTicks = 8;
// Going back after every tick would cost eight more ticks for each one.
constexpr std::size_t kRollbackEvery = 3;
constexpr std::size_t kNewSimulationEvery = 300;
constexpr std::size_t kNewSimulationTicks = 120;

// The second dungeon is this many sectors east and south of the first, and
// no higher or lower: a partition measures heights from the sea.
constexpr world::Sector kFarAway(60'000, 0, -40'000);

using sim::hash_bytes;

// The characters of a run beside the first: where each starts, and whether
// they stand there, asked for nothing, or are asked for what the first is.
struct Others {
    std::vector<world::Position> starts;
    bool stand = false;
};

// Somewhere to run: a dungeon, or a level in the land.
struct Site {
    world::Level level;
    // What makes the ground where the character goes, if the site's ground
    // is not all among its pieces.
    sim::GroundSource ground;
    // What has been placed there, if anything.
    sim::PlacedSource nearby;
    // Any characters beside the first, and the rules of every tick.
    Others others = {};
    sim::Rules rules = {};
};

Site site_at(world::Cell base) {
    return {.level = dungeon::make_first_dungeon(base), .ground = {}, .nearby = {}};
}

// Has the world say something to a simulation, as the game's host does; and
// all there is to say of a level's own objects.
void tell(sim::Simulation& simulation, game::PartitionMessage heard) {
    simulation.send_to_partition(heard.at, std::move(heard.name), std::move(heard.values));
}

void lay_out(sim::Simulation& simulation, const world::Level& level) {
    for (game::PartitionMessage& heard : game::make_object_messages(level)) {
        tell(simulation, std::move(heard));
    }
}

// How many of a level's own objects are of a kind.
std::size_t count_of(const world::Level& level, std::string_view kind) {
    return static_cast<std::size_t>(
        std::ranges::count(level.objects, kind, &world::LevelObject::kind));
}

// How many objects of a kind there are in a snapshot.
std::size_t count_of(const sim::Snapshot& snapshot, std::string_view kind) {
    return static_cast<std::size_t>(
        std::ranges::count(snapshot.objects.objects, kind, &sim::Object::kind));
}

// How many objects of a kind lie somewhere, and how many objects something
// holds.
std::size_t lying(const sim::Snapshot& snapshot, std::string_view kind) {
    return static_cast<std::size_t>(
        std::ranges::count_if(snapshot.objects.objects, [&](const sim::Object& object) {
            return object.kind == kind && object.owner == 0;
        }));
}

std::size_t held_by(const sim::Snapshot& snapshot, sim::ObjectId holder) {
    return static_cast<std::size_t>(
        std::ranges::count(snapshot.objects.objects, holder, &sim::Object::owner));
}

// The first character of each run: any others are numbered on from it.
constexpr sim::CharacterId kWho = 1;

// The same simulation, from scratch, each time one is wanted: with the
// first character at the start, and any others where they start.
sim::Simulation simulation_of(const Site& site) {
    sim::Simulation simulation(site.level.pieces, site.ground, site.level.portals, site.nearby,
                               game::load_kinds());
    lay_out(simulation, site.level);
    simulation.add_character(kWho, site.level.start);
    sim::CharacterId next = kWho;
    for (const world::Position& start : site.others.starts) {
        simulation.add_character(++next, start);
    }
    return simulation;
}

// What is asked of the first character of a site, and the same of every
// other unless they stand.
// Each character using what it would, of what is before it.
sim::Inputs using_all(const sim::Simulation& simulation) {
    sim::Inputs inputs;
    for (const sim::CharacterId who : simulation.get_characters()) {
        inputs[who] = {.use = simulation.find_usable_object(who).value_or(0)};
    }
    return inputs;
}

sim::Inputs asked_of_all(const Site& site, sim::Input input) {
    sim::Inputs inputs;
    inputs[kWho] = input;
    for (sim::CharacterId who = kWho + 1; who <= kWho + site.others.starts.size(); ++who) {
        inputs[who] = site.others.stand ? sim::Input{} : input;
    }
    return inputs;
}

// A level as if it had been placed in the world: none of it given at the
// start, and all of it there only as the character comes near, its pieces
// in groups by chunk as the places of the world have them.
Site placed_site(const world::Level& level) {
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

// The made-up land, whose ground is made where the character is.
Site land_site() {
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

// The walk across the land: east for 80 m, back west for 30 m, so that the
// ground that was left is come back to, then south-east, with a jump now and
// then.
sim::Input land_walk(std::size_t tick) {
    sim::Input input;
    if (tick < 800) {
        input.move_x = 127;
    } else if (tick < 1100) {
        input.move_x = -127;
    } else {
        input.move_x = 90;
        input.move_z = 90;
    }
    if (tick % 97 < 4) {
        input.buttons = sim::kJump;
    }
    return input;
}
constexpr std::size_t kLandTicks = 1800;

// A course to walk along east, with nothing to find a way round: a floor
// with a wall on either side, a ramp up onto a block and down again, a key
// on the floor, the door it opens, a portal which leads a little further
// on, and another which puts the character back near the start; both
// doorways face east. The floor crosses from one
// sector into the next, and the portal brings the character back. It is made here, so that it stays
// the same whatever is changed about dungeons.
constexpr world::Cell kCourseBase(4096 - 60, 40, 3000);
constexpr std::int32_t kCourseLong = 192;
constexpr std::int32_t kCourseWide = 12;

world::Level course(world::Cell base) {
    world::Level made;
    const auto put = [&](world::Cell low, world::Cell size, world::Shape shape, world::Side high) {
        made.pieces.push_back(world::make_grid_piece(shape, {.low = base + low, .size = size},
                                                     world::Surface::Stone, high));
    };
    const auto block = [&](world::Cell low, world::Cell size) {
        put(low, size, world::Shape::Box, world::Side::East);
    };
    // The floor a chunk at a time, so that when it is placed it comes in
    // groups; the walls, and one across the west end.
    for (std::int32_t x = -8; x < kCourseLong; x += world::kChunkCells) {
        block({x, -2, 0}, {std::min(world::kChunkCells, kCourseLong - x), 2, kCourseWide});
    }
    block({-8, 0, -2}, {kCourseLong + 8, 4, 2});
    block({-8, 0, kCourseWide}, {kCourseLong + 8, 4, 2});
    block({-10, 0, -2}, {2, 4, kCourseWide + 4});
    // Up a metre over four, along four, and down again.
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

Site course_site(world::Cell base) {
    return {.level = course(base), .ground = {}, .nearby = {}};
}

// Along the course, east at full speed, along the middle, through the
// doorways: a jump at the foot of the ramp, and now and then after that.
sim::Input course_walk(std::size_t tick) {
    sim::Input input{.move_x = 127, .move_z = 0, .buttons = 0};
    if (tick % 400 >= 100 && tick % 400 < 103) {
        input.buttons = sim::kJump;
    }
    return input;
}

// A wander about the first dungeon: a way at a time, each three eighths of
// a turn from the last, for a second and a half, with a jump now and then. It
// goes where it goes; it is there to come up against things.
sim::Input dungeon_wander(std::size_t tick) {
    using Way = std::array<std::int8_t, 2>;
    constexpr std::array kWays = {
        Way{127, 0},  Way{90, 90},   Way{0, 127},  Way{-90, 90},
        Way{-127, 0}, Way{-90, -90}, Way{0, -127}, Way{90, -90},
    };
    const Way& way = kWays.at((tick / 90 * 3) % kWays.size());
    sim::Input input{.move_x = way.at(0), .move_z = way.at(1), .buttons = 0};
    if (tick % 71 < 3) {
        input.buttons = sim::kJump;
    }
    return input;
}
constexpr std::size_t kWanderTicks = 1800;

// The reference run: what it was given, and the state after each tick.
struct Journal {
    std::vector<sim::Input> inputs;
    std::vector<sim::Snapshot> snapshots; // snapshots[i] is the state before tick i
    std::vector<std::uint64_t> hashes;    // hashes[i] is the hash after tick i
    std::uint32_t falls = 0;
    world::Vec3 walked; // from the start to where the run ended
    // How many times the character went from one sector into another, which
    // is how many times it was handed from one partition to the next.
    std::uint32_t sectors_entered = 0;
};

// Counts a tick on which the character came to be in another sector.
void count_sector(Journal& journal, world::Sector& in, const sim::Simulation& simulation) {
    const world::Sector now = simulation.get_character(kWho).feet.sector;
    if (now != in) {
        journal.sectors_entered += 1;
        in = now;
    }
}

// The run that the rest are held to, with these inputs; and now and then,
// what the first character comes to is used.
Journal walked_run(const Site& site, std::size_t ticks, sim::Input (*inputs)(std::size_t)) {
    Journal journal;
    sim::Simulation simulation = simulation_of(site);
    world::Sector in = simulation.get_character(kWho).feet.sector;
    for (std::size_t tick = 0; tick < ticks; ++tick) {
        sim::Input input = inputs(tick);
        if (tick % 5 == 0) {
            input.use = simulation.find_usable_object(kWho).value_or(0);
        }
        journal.inputs.push_back(input);
        journal.snapshots.push_back(simulation.save());
        simulation.step(asked_of_all(site, input), site.rules);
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
    std::fprintf(stderr,
                 "ersatsz-simcheck: %s: %" PRIu64 " ticks differ from the reference run, the "
                 "first at tick %zu\n",
                 what, mismatches.count, mismatches.first_tick);
    return false;
}

// The same inputs in the same place somewhere else.
Mismatches far_away_run(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    sim::Simulation simulation = simulation_of(site);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        simulation.step(asked_of_all(site, journal.inputs.at(tick)), site.rules);
        compare(mismatches, simulation, journal, tick);
    }
    return mismatches;
}

// Every few ticks, goes back and replays the last eight.
Mismatches rollback_run(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    sim::Simulation simulation = simulation_of(site);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        simulation.step(asked_of_all(site, journal.inputs.at(tick)), site.rules);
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
            simulation.step(asked_of_all(site, journal.inputs.at(replayed)), site.rules);
            compare(mismatches, simulation, journal, replayed);
        }
    }
    return mismatches;
}

// Loads snapshots into simulations that have never run.
Mismatches new_simulation_run(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    for (std::size_t from = kNewSimulationEvery; from < journal.inputs.size();
         from += kNewSimulationEvery) {
        sim::Simulation simulation = simulation_of(site);
        if (!simulation.restore(journal.snapshots.at(from))) {
            mismatches.count += 1;
            continue;
        }
        const std::size_t until = std::min(from + kNewSimulationTicks, journal.inputs.size());
        for (std::size_t tick = from; tick < until; ++tick) {
            simulation.step(asked_of_all(site, journal.inputs.at(tick)), site.rules);
            compare(mismatches, simulation, journal, tick);
        }
    }
    return mismatches;
}

// The ticks of a run on which what the character holds, has opened or has
// gone through changed.
std::vector<std::size_t> event_ticks(const Journal& journal) {
    std::vector<std::size_t> ticks;
    for (std::size_t tick = 0; tick + 1 < journal.snapshots.size(); ++tick) {
        const sim::Snapshot& was = journal.snapshots.at(tick);
        const sim::Snapshot& is = journal.snapshots.at(tick + 1);
        const sim::Snapshot::Character& before = was.characters.front();
        const sim::Snapshot::Character& after = is.characters.front();
        if (held_by(was, before.id) != held_by(is, after.id) ||
            count_of(was, "door") != count_of(is, "door") ||
            before.controller.portals_used != after.controller.portals_used) {
            ticks.push_back(tick);
        }
    }
    return ticks;
}

// Loads the snapshot from a second before each of some ticks into a
// simulation that has never run, and steps on from there across the tick and
// a second past it.
Mismatches new_simulation_run_across(const Site& site, const Journal& journal,
                                     const std::vector<std::size_t>& ticks) {
    constexpr std::size_t kEitherSide = 60;
    Mismatches mismatches;
    for (const std::size_t event : ticks) {
        const std::size_t from = event > kEitherSide ? event - kEitherSide : 0;
        sim::Simulation simulation = simulation_of(site);
        if (!simulation.restore(journal.snapshots.at(from))) {
            mismatches.count += 1;
            continue;
        }
        const std::size_t until = std::min(event + kEitherSide, journal.inputs.size());
        for (std::size_t tick = from; tick < until; ++tick) {
            simulation.step(asked_of_all(site, journal.inputs.at(tick)), site.rules);
            compare(mismatches, simulation, journal, tick);
        }
    }
    return mismatches;
}

// Pieces that are on no grid are stood on where their shapes say they are. A
// character is put down over the middle of each of these, a slab turned
// about the upright and one tipped as well, and has to come to rest with its
// feet on the top: with the slab's solid just under them and not over them.
bool stands_on_turned() {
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
        sim::Simulation simulation({slab});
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
            std::fprintf(stderr,
                         "ersatsz-simcheck: the character did not come to rest on a slab turned "
                         "(%d, %d, %d, %d)\n",
                         turn.x, turn.y, turn.z, turn.w);
            good = false;
        }
    }
    return good;
}

// How many dungeons made by rule are played, how long the bot is given to
// get round one, and how long to try to climb a drop.
constexpr std::uint64_t kMadeDungeons = 16;
constexpr std::uint64_t kOtherShapes = 4;
constexpr std::size_t kMadeTicks = std::size_t{60} * 60 * 10;
constexpr std::size_t kClimbTicks = std::size_t{60} * 10;

// How a bot got on that was put at a start and given places to walk to.
struct Walked {
    // Whether it got to the last of them in the ticks it had, without
    // falling out of the world.
    bool round = false;
    // How many times it went through a portal, and how many doors it opened.
    std::uint32_t portals = 0;
    std::size_t doors = 0;
};

Walked walk(const world::Level& dungeon, const world::Position& start,
            const std::vector<world::Position>& places, std::size_t ticks) {
    sim::Simulation simulation(dungeon.pieces, {}, dungeon.portals, {}, game::load_kinds());
    lay_out(simulation, dungeon);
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

// Whether a dungeon made by rule can be played as its plan says: every way
// of it can be taken, with the key for every door picked up before it is
// come to, the last of them to the way out, which puts the bot back where it
// began; no drop can be climbed; and no door can be got through without its
// key. Counts its drops and doors.
bool plays(const dungeon::GeneratedDungeon& made, const char* what, std::uint64_t seed,
           std::size_t& drops, std::size_t& doors) {
    bool good = true;
    const world::Level& dungeon = made.level;
    const Walked round = walk(dungeon, dungeon.start, dungeon.circuit, kMadeTicks);
    if (!round.round || round.portals != 1 || round.doors != count_of(dungeon, "door")) {
        std::fprintf(stderr,
                     "ersatsz-simcheck: the bot did not get round the %s made from seed %" PRIu64
                     " and out by its way out\n",
                     what, seed);
        good = false;
    }
    for (const std::array<world::Position, 2>& drop : made.drops) {
        drops += 1;
        if (walk(dungeon, drop.at(1), {drop.at(1), drop.at(0)}, kClimbTicks).round) {
            std::fprintf(stderr,
                         "ersatsz-simcheck: the bot climbed a drop in the %s made from seed "
                         "%" PRIu64 "\n",
                         what, seed);
            good = false;
        }
    }
    for (const std::array<world::Position, 2>& door : made.doors) {
        doors += 1;
        if (walk(dungeon, door.at(0), {door.at(0), door.at(1)}, kClimbTicks).round) {
            std::fprintf(stderr,
                         "ersatsz-simcheck: the bot got through a door without its key in the %s "
                         "made from seed %" PRIu64 "\n",
                         what, seed);
            good = false;
        }
    }
    return good;
}

// The pieces that rooms are made of can be got about in as they say: in
// each by itself, the bot follows every path of the piece out and back.
bool walks_room_pieces() {
    bool good = true;
    const std::vector<world::Level> trials =
        dungeon::make_design_test_levels(dungeon::kFirstDungeonBase);
    for (std::size_t piece = 0; piece < trials.size(); ++piece) {
        const world::Level& trial = trials.at(piece);
        if (!walk(trial, trial.start, trial.circuit, kMadeTicks).round) {
            const std::string name(dungeon::get_room_designs().at(piece).name);
            std::fprintf(stderr,
                         "ersatsz-simcheck: the bot did not get round the room piece called %s\n",
                         name.c_str());
            good = false;
        }
    }
    return good;
}

// Dungeons made by rule can be played: some in the usual envelope, and a
// few in a shaft and in a gallery.
bool plays_made_dungeons() {
    bool good = walks_room_pieces();
    std::size_t drops = 0;
    std::size_t doors = 0;
    for (std::uint64_t seed = 1; seed <= kMadeDungeons; ++seed) {
        good = plays(dungeon::generate_dungeon(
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
        good = plays(dungeon::generate_dungeon(seed, shaft), "shaft", seed, drops, doors) && good;
        good =
            plays(dungeon::generate_dungeon(seed, gallery), "gallery", seed, drops, doors) && good;
    }
    std::printf("ersatsz-simcheck: %zu room pieces, %" PRIu64
                " dungeons made by rule, %zu drops and %zu locked doors in them\n",
                dungeon::get_room_designs().size(), kMadeDungeons + (2 * kOtherShapes), drops,
                doors);
    return good;
}

// The course as if it had been placed in the world, so that it is there only
// as the character comes near: pieces, door, key and portal. The run along it
// comes out the same when it goes back, or starts from a snapshot, and has as
// many keys, doors and portals on the way as the course given at the start.
// Its bodies are not those of the course given at the start, so its hashes
// are its own.
bool plays_placed(const Site& given, std::size_t ticks, std::size_t events) {
    const Site placed = placed_site(given.level);
    const Journal near = walked_run(placed, ticks, course_walk);
    bool good = report("placed, going back and replaying", rollback_run(placed, near));
    good = report("placed, loading into a new partition", new_simulation_run(placed, near)) && good;
    const std::vector<std::size_t> near_events = event_ticks(near);
    good = report("placed, across a key, a door and a portal, loading into a new partition",
                  new_simulation_run_across(placed, near, near_events)) &&
           good;
    if (near.falls != 0 || near_events.size() != events) {
        std::fprintf(stderr, "ersatsz-simcheck: the walk along the placed course did not go as "
                             "the walk along the course given at the start\n");
        good = false;
    }
    return good;
}

// The course with a second character two metres south of the first, off
// the line the key and the doorways are on.
Site duo_site(world::Cell base) {
    Site site = course_site(base);
    site.others.starts.push_back(world::add_offset(site.level.start, {0.0F, 0.0F, 2.0F}));
    return site;
}

// Two characters on the course, asked for the same: the first goes exactly
// as it did alone, `alone`, and the second, which never comes to the key
// and holds none, goes through the door the first has opened and on to the
// end of the course. The run comes out the same far off, when it goes
// back, and when it starts from a snapshot.
bool plays_together(std::size_t ticks, const Journal& alone, const Journal& together) {
    const Site here = duo_site(kCourseBase);
    bool good =
        report("two together, in another part of the world",
               far_away_run(duo_site(kCourseBase + world::get_first_cell(kFarAway)), together));
    good = report("two together, going back and replaying", rollback_run(here, together)) && good;
    good =
        report("two together, loading into a new partition", new_simulation_run(here, together)) &&
        good;
    for (std::size_t tick = 0; tick < ticks; ++tick) {
        if (together.snapshots.at(tick).characters.at(0) !=
            alone.snapshots.at(tick).characters.at(0)) {
            std::fprintf(stderr,
                         "ersatsz-simcheck: with another beside it, the character does not go "
                         "as it did alone, from tick %zu\n",
                         tick);
            good = false;
            break;
        }
    }
    const sim::Snapshot& end = together.snapshots.back();
    const sim::Snapshot::Character& second = end.characters.at(1);
    const world::Position& door = here.level.objects.back().position;
    sim::Simulation simulation = simulation_of(here);
    if (!simulation.restore(end)) {
        return false;
    }
    const float past_door = world::get_offset(door, simulation.get_character(kWho + 1).feet).x;
    if (count_of(end, "door") != 0 || lying(end, "key") != 0 || held_by(end, second.id) != 0 ||
        second.controller.portals_used != 0 || past_door < 20.0F) {
        std::fprintf(stderr, "ersatsz-simcheck: a door one character opened was not open to "
                             "another that has not its key\n");
        good = false;
    }
    return good;
}

// The course with a second character standing on the first one's way, 30
// cm into the sector after the one it starts in, and characters solid to
// each other.
constexpr std::size_t kMeetTicks = 480;
Site meet_site(world::Cell base) {
    Site site = course_site(base);
    // How far along the course the line between the two sectors is.
    const world::Cell line(4096 - kCourseBase.x, 0, kCourseWide / 2);
    site.others.starts.push_back(
        world::add_offset(world::make_position(base + line), {0.3F, 0.0F, 0.0F}));
    site.others.stand = true;
    site.rules.characters_collide = true;
    return site;
}

// A character walks into one that stands in its way over a sector's line:
// it is stopped by it, from the sector before, and does not shove it. Once
// they are solid no longer, it goes on through. The run comes out the same
// far off, when it goes back, and when it starts from a snapshot.
bool plays_meeting(const Journal& met) {
    const Site here = meet_site(kCourseBase);
    bool good = report("two meeting, in another part of the world",
                       far_away_run(meet_site(kCourseBase + world::get_first_cell(kFarAway)), met));
    good = report("two meeting, going back and replaying", rollback_run(here, met)) && good;
    good =
        report("two meeting, loading into a new partition", new_simulation_run(here, met)) && good;
    sim::Simulation simulation = simulation_of(here);
    if (!simulation.restore(met.snapshots.back())) {
        return false;
    }
    const sim::CharacterView walker = simulation.get_character(kWho);
    const sim::CharacterView stander = simulation.get_character(kWho + 1);
    const float apart = world::get_offset(walker.feet, stander.feet).x;
    const world::Vec3 shoved = world::get_offset(here.others.starts.front(), stander.feet);
    if (walker.feet.sector == stander.feet.sector || apart < 2.0F * sim::kCharacterRadius ||
        apart > (2.0F * sim::kCharacterRadius) + 0.1F || std::hypot(shoved.x, shoved.z) > 0.01F) {
        std::fprintf(stderr,
                     "ersatsz-simcheck: a character was not stopped by one standing in its way "
                     "in the next sector: %.3f m short of it, which it moved %.3f m\n",
                     static_cast<double>(apart),
                     static_cast<double>(std::hypot(shoved.x, shoved.z)));
        good = false;
    }
    for (int tick = 0; tick < 60; ++tick) {
        simulation.step({{kWho, course_walk(0)}});
    }
    if (world::get_offset(simulation.get_character(kWho).feet, stander.feet).x > -1.0F) {
        std::fprintf(stderr, "ersatsz-simcheck: a character did not go through another once "
                             "they were solid no longer\n");
        good = false;
    }
    return good;
}

// The ids of objects: makers that take from ranges of their own never give
// the same id, what a maker does not use comes back and is handed out
// again, what it used never is, and one that runs low is given more.
bool ids_hold() {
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
    // The first rests and comes up again: it has the range it gave back,
    // less what it used.
    const std::vector<sim::IdRange> left = one.take_all();
    all.release(left);
    sim::IdPool again;
    again.add(all.allocate());
    good = left.size() == 1 && again.get_ranges() == left && good;
    for (int i = 0; i < 1000; ++i) {
        good = given.insert(again.take()).second && good;
    }
    // One with little left is given more before it runs out: here, the
    // rest of what the last one gave back.
    const sim::IdRange rest = again.take_all().front();
    sim::IdPool low;
    low.add({.first = rest.first, .end = rest.first + 10});
    all.release({{.first = rest.first + 10, .end = rest.end}});
    all.refill(low);
    good = low.count_left() == rest.get_size() && low.get_ranges().size() == 2 && good;
    // When all is given back, what was never used is whole again: one run
    // between the ids the two used, and all above the second's untouched.
    all.release(low.take_all());
    all.release(two.take_all());
    const sim::ObjectId first = sim::IdAllocator::kFirstId;
    const sim::ObjectId second = first + sim::IdAllocator::kBlockSize;
    good = *given.begin() == first &&
           all.get_free() == std::vector<sim::IdRange>{{.first = first + 2000, .end = second}} &&
           all.get_next() == second + 1000 && good;
    if (!good) {
        std::fprintf(stderr,
                     "ersatsz-simcheck: the ids of objects are not given as they should be\n");
    }
    return good;
}

// The baddies there are in a simulation.
std::vector<sim::ObjectInfo> baddies_of(const sim::Simulation& simulation) {
    std::vector<sim::ObjectInfo> baddies = simulation.get_objects();
    std::erase_if(baddies, [](const sim::ObjectInfo& object) { return object.kind != "baddie"; });
    return baddies;
}

// An object that a script drives and that walks: a baddie ten metres off,
// over a sector's line, comes up to a character that stands still, stops
// short of it and does not shove it; the same comes of going on from a
// snapshot in a new simulation; and a character that lands on the baddie's
// head is rid of it.
bool baddie_chases() {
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
    const std::vector<sim::ObjectInfo> came = baddies_of(simulation);
    if (came.size() != 1) {
        std::fprintf(stderr, "ersatsz-simcheck: a baddie told of is not there\n");
        return false;
    }
    const world::Vec3 off =
        world::get_offset(came.front().position, simulation.get_character(kWho).feet);
    const world::Vec3 shoved = world::get_offset(start, simulation.get_character(kWho).feet);
    bool good = true;
    if (std::hypot(off.x, off.z) > 1.5F || std::hypot(off.x, off.z) < 0.6F ||
        std::hypot(shoved.x, shoved.z) > 0.01F) {
        std::fprintf(stderr,
                     "ersatsz-simcheck: a baddie did not come up to a character and stop: it is "
                     "%.2f m off, and the character %.2f m from where it stood\n",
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
        std::fprintf(stderr, "ersatsz-simcheck: a baddie does not go the same from a snapshot\n");
        good = false;
    }
    // Put down well over its head, the character falls and lands on it:
    // it is there while the character is still high over it, and then
    // gone.
    static_cast<void>(simulation.remove_character(kWho));
    simulation.add_character(kWho, world::add_offset(came.front().position, {0.0F, 3.0F, 0.0F}));
    simulation.step({}, rules);
    const bool there_yet = baddies_of(simulation).size() == 1;
    for (int tick = 0; tick < 60; ++tick) {
        simulation.step({}, rules);
    }
    if (!there_yet || !baddies_of(simulation).empty()) {
        std::fprintf(stderr, "ersatsz-simcheck: a baddie is not rid of by being landed on, and "
                             "only by that\n");
        good = false;
    }
    return good;
}

// A number an object carries by a name, or nought.
double number_of(const sim::Value* carried) {
    const double* number = carried != nullptr ? std::get_if<double>(carried) : nullptr;
    return number != nullptr ? *number : 0.0;
}

// Rules for a check of what a turn asks for: a pile of coins, which does
// nothing; a grabber, which adds the coins of any pile near it to its own
// and destroys the pile; and a partition that, told to, makes a pile and
// two grabbers by it.
class Pile final : public sim::Kind {
public:
    void step(sim::Turn& /*turn*/) const override {}
};

class Grabber final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        for (const sim::ObjectId other : turn.find_near(4.0F)) {
            const std::optional<sim::ObjectInfo> seen = turn.find_object(other);
            if (seen && seen->kind == "pile") {
                turn.set_value(turn.get_self(), "coins",
                               number_of(turn.get_value(turn.get_self(), "coins")) +
                                   number_of(turn.get_value(other, "coins")));
                turn.destroy(other);
            }
        }
    }
};

class Setting final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        for (const sim::Message& message : turn.get_messages()) {
            const sim::Value* at = sim::find_value(message.values, "at");
            if (const auto* place = at != nullptr ? std::get_if<world::Position>(at) : nullptr) {
                static_cast<void>(turn.make("pile", *place, {{"coins", 5.0}}));
                static_cast<void>(turn.make("grabber", *place, {}));
                static_cast<void>(turn.make("grabber", *place, {}));
            }
        }
    }
};

// Two turns that would each have the same pile in one tick: one has all
// of it, and the other, whose turn came after, has nothing of what it
// asked for, so that there are as many coins after as before.
bool turns_are_whole(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Kinds kinds;
    kinds.emplace("partition", std::make_unique<Setting>());
    kinds.emplace("pile", std::make_unique<Pile>());
    kinds.emplace("grabber", std::make_unique<Grabber>());
    sim::Simulation simulation(floor, {}, {}, {}, std::move(kinds));
    simulation.send_to_partition(at, "set", {{"at", at}});
    simulation.add_character(kWho, at);
    for (int tick = 0; tick < 4; ++tick) {
        simulation.step({});
    }
    double coins = 0.0;
    std::size_t piles = 0;
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        coins += number_of(simulation.get_value(object.id, "coins"));
        piles += object.kind == "pile" ? 1 : 0;
    }
    if (piles != 0 || coins != 5.0) {
        std::fprintf(stderr,
                     "ersatsz-simcheck: two turns that took one pile of 5 coins in a tick left "
                     "%zu piles and %.0f coins\n",
                     piles, coins);
        return false;
    }
    return true;
}

// What is over a column that no character is near is not in the
// simulation: a key lies near a character; when the character is far off
// it is at rest, with whoever keeps it; and it is there again, the same,
// when the character is back. A simulation that keeps nothing itself has
// it only when it is given it.
bool columns_rest(const std::vector<world::Piece>& floor, const world::Position& at) {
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
    const std::vector<sim::ObjectInfo> near = simulation.get_objects();
    const std::vector<sim::ColumnContents> columns = simulation.get_column_contents();
    put_at(simulation, far);
    const bool rests = simulation.get_objects().empty();
    // One that keeps nothing: the same as far as here, and then given
    // the column, or not.
    sim::Simulation following(floor, {}, {}, {}, game::load_kinds());
    following.set_storage(sim::get_empty_storage());
    const bool followed =
        following.restore(simulation.save()) && following.hash() == simulation.hash();
    put_at(simulation, world::add_offset(at, {3.0F, 0.0F, 0.0F}));
    const std::vector<sim::ObjectInfo> back = simulation.get_objects();
    put_at(following, world::add_offset(at, {3.0F, 0.0F, 0.0F}));
    const bool without = following.get_objects().empty();
    put_at(following, far);
    static_cast<void>(following.remove_character(kWho));
    following.add_character(kWho, world::add_offset(at, {3.0F, 0.0F, 0.0F}));
    for (const sim::ColumnContents& column : columns) {
        following.load_column(column);
    }
    following.step({});
    following.step({});
    const bool given =
        following.get_objects().size() == 1 && following.get_objects().front().kind == "key";
    if (near.size() != 1 || columns.size() != 1 || !rests || back.size() != 1 ||
        back.front().id != near.front().id || back.front().kind != "key" || !followed || !without ||
        !given) {
        std::fprintf(stderr,
                     "ersatsz-simcheck: what is over a column does not rest when nobody is near "
                     "and wake the same when someone is: %zu near, at rest %d, %zu back, "
                     "followed %d, without %d, given %d\n",
                     near.size(), rests ? 1 : 0, back.size(), followed ? 1 : 0, without ? 1 : 0,
                     given ? 1 : 0);
        return false;
    }
    return true;
}

// Objects are owned, and are not lost: of two characters that use a key
// in one tick, one holds it; it goes out of the simulation with that
// character, and is held again when the character is back with it; laid
// down, it is there for another to take; and it is gone with whoever
// holds it, and not before.
bool objects_are_owned() {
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
            std::fprintf(stderr, "ersatsz-simcheck: %s\n", what);
            good = false;
        }
    };
    steps(4);
    expect(lying(simulation.save(), "key") == 1, "a key was taken by one who did not use it");
    simulation.step(using_all(simulation));
    expect(keys() == 1 && simulation.get_held_objects(kWho).size() == 1 &&
               simulation.get_held_objects(kOther).empty(),
           "a key two characters used in one tick is not held by just the first");
    // Away, the first has taken it out with it: it is nowhere in the
    // simulation, a snapshot of which stands the same, and it is held
    // again when the character is back with it.
    std::vector<sim::Object> held = simulation.remove_character(kWho);
    steps(4);
    sim::Simulation again(floor, {}, {}, {}, game::load_kinds());
    expect(held.size() == 1 && held.front().kind == "key" && held.front().owner == kWho &&
               keys() == 0 && simulation.get_held_objects(kOther).empty() &&
               again.restore(simulation.save()) && again.hash() == simulation.hash(),
           "what a character holds does not go out of the simulation with it");
    // Given with what is not its own, and with the key twice, it holds the
    // key once.
    sim::Object others = held.front();
    others.id += 1;
    others.owner = kOther;
    held.push_back(others);
    held.push_back(held.front());
    simulation.add_character(kWho, at, held);
    steps(2);
    expect(keys() == 1 && simulation.get_held_objects(kWho).size() == 1 &&
               simulation.get_held_objects(kOther).empty(),
           "a character that is back does not hold just what it held");
    // Laid down, it is the other's to take.
    simulation.put_object(simulation.get_held_objects(kWho).front().id,
                          world::add_offset(at, {12.0F, 0.0F, 0.0F}));
    steps(2);
    expect(lying(simulation.save(), "key") == 1, "an object laid down does not lie there");
    static_cast<void>(simulation.remove_character(kOther));
    simulation.add_character(kOther, world::add_offset(at, {12.0F, 0.0F, 0.0F}));
    steps(2);
    simulation.step(using_all(simulation));
    expect(keys() == 1 && simulation.get_held_objects(kOther).size() == 1 &&
               simulation.get_held_objects(kWho).empty(),
           "a key laid down is not taken by one who uses it");
    // Taken out and not kept, a character is destroyed, and what it held.
    expect(simulation.remove_character(kWho).empty() && keys() == 1,
           "a character that held nothing took something with it");
    static_cast<void>(simulation.remove_character(kOther));
    expect(keys() == 0 && !simulation.has_character(kOther),
           "what a character held is still there when the character is gone");
    return turns_are_whole(floor, at) && columns_rest(floor, at) && good;
}

// What a character puts down lies on the ground before it, whether it stands
// there or is in the air, with all it carried, and can be taken again; or
// at its feet, where the ground ends before it. It puts down only what it
// holds, and nothing where there is no ground.
bool objects_are_put_down() {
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
    simulation.add_character(kOther, world::add_offset(at, {1.2F, 0.0F, 0.0F}));
    simulation.step({});
    simulation.step({});
    bool good = true;
    const auto expect = [&](bool held, const char* what) {
        if (!held) {
            std::fprintf(stderr, "ersatsz-simcheck: %s\n", what);
            good = false;
        }
    };
    const sim::ObjectId key = simulation.find_usable_object(kWho).value_or(0);
    const auto seen = [&] {
        const std::vector<sim::ObjectInfo> all = simulation.get_objects();
        const auto found = std::ranges::find(all, key, &sim::ObjectInfo::id);
        return found != all.end() ? *found : sim::ObjectInfo{};
    };
    // Lying on the floor, so far before a character that is over it.
    const auto lies_before = [&](const sim::CharacterView& by, float far) {
        const world::Vec3 off = world::get_offset(by.feet, seen().position);
        const float over = world::get_offset(at, seen().position).y;
        return seen().id == key && seen().owner == 0 && std::abs(over) < 0.05F &&
               std::hypot(off.x - (by.facing.x * far), off.z - (by.facing.z * far)) < 0.01F;
    };
    simulation.step({{kWho, {.drop = key}}, {kOther, {.use = key}}});
    simulation.step({{kWho, {.drop = key}}});
    expect(key != 0 && seen().owner == kOther, "a character put down what is in another's hands");
    const sim::CharacterView stood = simulation.get_character(kOther);
    simulation.step({{kOther, {.drop = key}}});
    const sim::Value* lock = simulation.get_value(key, "lock");
    expect(lies_before(stood, 0.8F) && lock != nullptr && std::get_if<double>(lock) != nullptr &&
               *std::get_if<double>(lock) == 4.0,
           "what a character puts down does not lie before it as it was");
    simulation.step({{kOther, {.use = key}}});
    expect(seen().owner == kOther, "what was put down cannot be taken again");
    // From the air; and from past the floor's edge, over nothing.
    const auto put = [&](world::Vec3 off) {
        std::vector<sim::Object> holding = simulation.remove_character(kOther);
        simulation.add_character(kOther, world::add_offset(at, off), std::move(holding));
        const sim::CharacterView from = simulation.get_character(kOther);
        simulation.step({{kOther, {.drop = key}}});
        return from;
    };
    static_cast<void>(put({60.0F, 0.0F, 0.0F}));
    expect(seen().owner == kOther, "something was put down over nothing");
    const sim::CharacterView up = put({2.0F, 5.0F, 0.0F});
    expect(lies_before(up, 0.8F),
           "what is put down in the air does not lie on the ground under it");
    // Again, from the edge of the floor, five metres from its middle.
    const world::Vec3 out = simulation.get_character(kOther).facing;
    std::vector<sim::Object> none = simulation.remove_character(kOther);
    simulation.add_character(kOther, world::add_offset(seen().position, {0.0F, 0.0F, 0.5F}),
                             std::move(none));
    simulation.step({{kOther, {.use = key}}});
    const sim::CharacterView edge = put(out * 4.8F);
    expect(lies_before(edge, 0.0F), "what is put down at an edge goes over it");
    const sim::Input both = sim::merge_inputs({.drop = 5}, {.move_x = 1});
    expect(both.drop == 5 && both.move_x == 1 &&
               sim::predict_input(both) == sim::Input{.move_x = 1},
           "what is asked to be put down is lost, or asked again");
    return good;
}

// What can be used, and by whom: the nearest that is within reach and not
// behind; not what is far off or in another's hands, whoever asks; with
// nothing but what they hold; and what is used once is used once, whatever
// is asked while it is.
bool objects_are_used() {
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
        std::vector<sim::Object> holding = simulation.remove_character(kWho);
        simulation.add_character(kWho, world::add_offset(at, {east, 0.0F, 0.0F}),
                                 std::move(holding));
        simulation.step({});
        simulation.step({});
    };
    const auto doors = [&] { return count_of(simulation.save(), "door"); };
    bool good = true;
    const auto expect = [&](bool held, const char* what) {
        if (!held) {
            std::fprintf(stderr, "ersatsz-simcheck: %s\n", what);
            good = false;
        }
    };
    // Two keys, a metre either side; one nearer, and one too far; and two
    // doors further east. The character faces along one of them.
    lay("key", 1.0, -1.0F);
    lay("key", 2.0, 1.2F);
    lay("key", 3.0, 6.0F);
    lay("door", 1.0, 9.0F);
    lay("door", 2.0, 12.0F);
    simulation.add_character(kWho, at);
    simulation.add_character(kOther, world::add_offset(at, {9.0F, 0.0F, -1.0F}));
    simulation.step({{kWho, {.move_x = 1}}});
    simulation.step({});
    const float facing = simulation.get_character(kWho).facing.x;
    expect(facing != 0.0F &&
               lock_of(simulation.find_usable_object(kWho)) == (facing > 0.0F ? 2.0 : 1.0),
           "what is before a character is not what it would use");
    // What is asked for is not taken on trust.
    std::map<double, sim::ObjectId> keys;
    std::map<double, sim::ObjectId> shut;
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        (object.kind == "key" ? keys : shut)[lock_of(object.id)] = object.id;
    }
    simulation.step({{kWho, {.use = keys[3.0]}}});
    expect(simulation.get_held_objects(kWho).empty(), "a character used what is out of its reach");
    simulation.step({{kWho, {.use = keys[1.0]}}, {kOther, {.use = keys[3.0]}}});
    simulation.step({{kWho, {.use = keys[2.0]}}});
    expect(simulation.get_held_objects(kWho).size() == 2,
           "a character did not take two keys it used");
    simulation.step({{kOther, {.use = keys[2.0]}}});
    simulation.step({{kOther, {.use = shut[1.0], .use_with = keys[1.0]}}});
    expect(simulation.get_held_objects(kWho).size() == 2 &&
               simulation.get_held_objects(kOther).empty() && doors() == 2,
           "a character used what is in another's hands");
    // With the wrong key a door stays shut, and with the right one, or
    // none said, it opens, and has used the key up.
    put(8.5F);
    simulation.step({{kWho, {.use = shut[1.0], .use_with = keys[2.0]}}});
    expect(simulation.get_held_objects(kWho).size() == 2 && doors() == 2,
           "a door opened with another's key");
    simulation.step({{kWho, {.use = shut[1.0], .use_with = keys[1.0]}}});
    expect(simulation.get_held_objects(kWho).size() == 1 && doors() == 1,
           "a door used with its key is not gone, and the key with it");
    put(11.5F);
    simulation.step({{kWho, {.use = shut[2.0]}}});
    expect(simulation.get_held_objects(kWho).empty() && doors() == 0,
           "a door used by one who holds its key is not gone, and the key with it");
    // Asked for in two ticks and taken in one, or not heard of again.
    const sim::Input both = sim::merge_inputs({.use = 5, .use_with = 6}, {.move_x = 1});
    expect(both.use == 5 && both.use_with == 6 && both.move_x == 1 &&
               sim::predict_input(both) == sim::Input{.move_x = 1},
           "what is asked once is lost, or asked again");
    return objects_are_put_down() && good;
}

// What is laid is its site's: of two sites with a door of the same number, a
// key opens only its own site's; one of a site's objects that lies there
// already is not laid again; and when a site is gone, or made again, what
// lies there of it goes, what is new of it is there, and what is another
// site's is left.
bool objects_are_a_sites() {
    // All of it over one column of sectors.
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
            std::fprintf(stderr, "ersatsz-simcheck: %s\n", what);
            good = false;
        }
    };
    // The character takes the key of the first site, and then uses the door
    // of the second.
    lay("key", 1.0, 0.0, 0.0F);
    simulation.add_character(kWho, at);
    steps(4);
    simulation.step(using_all(simulation));
    lay("door", 2.0, 1.0, 0.5F);
    steps(2);
    simulation.step(using_all(simulation));
    expect(simulation.get_held_objects(kWho).size() == 1 && count("door") == 1,
           "a site's key opened another site's door");
    lay("door", 1.0, 1.0, 10.0F);
    lay("door", 1.0, 1.0, 10.0F);
    steps(2);
    lay("door", 1.0, 1.0, 10.0F);
    steps(2);
    expect(count("door") == 2, "an object of a site that lies there already was laid again");
    // Made again: gone, and laid anew, all in one tick.
    simulation.send_to_partition(at, "remove_site_objects", {{"site", 1.0}});
    lay("door", 1.0, 1.0, 12.0F);
    steps(2);
    expect(count("door") == 2, "a site made again has not its new objects in place of its old");
    simulation.send_to_partition(at, "remove_site_objects", {{"site", 1.0}});
    steps(2);
    expect(count("door") == 1 && simulation.get_held_objects(kWho).size() == 1,
           "a site that is gone did not take just what lay there of it");
    // The other's is out of the way, for it to be its own that is before it.
    simulation.send_to_partition(at, "remove_site_objects", {{"site", 2.0}});
    lay("door", 1.0, 1.0, 0.5F);
    steps(4);
    simulation.step(using_all(simulation));
    expect(count("door") == 0, "a site's key did not open its own door");
    return good;
}

int run(std::size_t ticks) {
    const physics::Runtime runtime;
    const Site here = course_site(kCourseBase);
    const Site far_away = course_site(kCourseBase + world::get_first_cell(kFarAway));
    const Journal journal = walked_run(here, ticks, course_walk);
    bool good = report("in another part of the world", far_away_run(far_away, journal));
    good = report("going back and replaying", rollback_run(here, journal)) && good;
    good = report("loading into a new partition", new_simulation_run(here, journal)) && good;
    // The snapshots that takes are wherever they fall. These are from just
    // before a key is picked up, a door opened and a portal gone through.
    const std::vector<std::size_t> events = event_ticks(journal);
    good = report("across a key, a door and a portal, loading into a new partition",
                  new_simulation_run_across(here, journal, events)) &&
           good;
    good = plays_placed(here, ticks, events.size()) && good;
    const Journal together = walked_run(duo_site(kCourseBase), ticks, course_walk);
    good = plays_together(ticks, journal, together) && good;
    const Journal met = walked_run(meet_site(kCourseBase), kMeetTicks, course_walk);
    good = plays_meeting(met) && good;

    // About the first dungeon, coming up against what it is made of.
    const Site first = site_at(dungeon::kFirstDungeonBase);
    const Journal wander = walked_run(first, kWanderTicks, dungeon_wander);
    good = report("in the first dungeon, going back and replaying", rollback_run(first, wander)) &&
           good;
    good = report("in the first dungeon, loading into a new partition",
                  new_simulation_run(first, wander)) &&
           good;

    // Across the land, the ground comes and goes as the character does. A
    // run that goes back, or that starts from a snapshot, has to find the
    // same ground under it as the run that walked straight there.
    const Site land = land_site();
    const Journal walk = walked_run(land, kLandTicks, land_walk);
    good = report("across the land, going back and replaying", rollback_run(land, walk)) && good;
    good =
        report("across the land, loading into a new partition", new_simulation_run(land, walk)) &&
        good;

    std::uint64_t sum = sim::kHashStart;
    for (const Journal* run : {&journal, &together, &met, &wander, &walk}) {
        for (const std::uint64_t value : run->hashes) {
            sum = hash_bytes(sum, value, 8);
        }
    }
    const double across =
        std::hypot(static_cast<double>(walk.walked.x), static_cast<double>(walk.walked.z));
    std::printf("ersatsz-simcheck: %zu ticks along the course, into another sector %" PRIu32
                " times, %zu keys, doors and portals, %" PRIu32 " falls; %zu ticks in the first "
                "dungeon; %.0f m across the land, into another sector %" PRIu32 " times, %" PRIu32
                " falls; checksum %016" PRIx64 "\n",
                ticks, journal.sectors_entered, events.size(), journal.falls, kWanderTicks, across,
                walk.sectors_entered, walk.falls, sum);
    // The course has to cross from sector to sector, and have a key, a door
    // and a portal on the way, or it would not show what it is there for.
    if (journal.sectors_entered == 0 || events.size() < 3 || journal.falls != 0) {
        std::fprintf(stderr, "ersatsz-simcheck: the walk along the course went wrong\n");
        good = false;
    }
    if (walk.sectors_entered == 0 || walk.falls != 0 || across < 60.0) {
        std::fprintf(stderr, "ersatsz-simcheck: the walk across the land went wrong\n");
        good = false;
    }
    good = ids_hold() && good;
    good = baddie_chases() && good;
    good = objects_are_owned() && good;
    good = objects_are_used() && good;
    good = objects_are_a_sites() && good;
    good = stands_on_turned() && good;
    good = plays_made_dungeons() && good;
    return good ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 3600);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-simcheck: %s\n", error.what());
        return 1;
    }
}
