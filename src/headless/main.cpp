// The simulation with no window: what a server or a test runs.
//
//   ersatsz-headless [TICKS]
//
// For now it is a check of the simulation. A bot walks the first dungeon for
// TICKS ticks, and the run is repeated three other ways, comparing a hash of
// the whole state after every tick:
//
//   1. The reference run. The inputs the bot gives are kept; the other runs
//      replay them. Its hashes make the checksum that `build.py check`
//      compares with the recorded one, so every machine and configuration has
//      to agree on it.
//   2. The same dungeon built a long way off, in another part of the world.
//      A partition measures from its own origin, so every hash must match.
//   3. A run that keeps going back eight ticks and replaying them, as a client
//      does when a late input arrives.
//   4. Snapshots loaded into brand new partitions and stepped on from there,
//      as when a game is loaded or a server sends a region.
//
// The last two are done again in a dungeon made by rule, in which the bot
// picks up a key, opens a door with it and goes out through the dungeon's
// portal. Going back covers every tick. New partitions are also started from
// a second before each of those three things and stepped across it.
//
// The bot must also get round the dungeon at least once, which proves that
// every jump on its way can be made and every ramp walked.
//
// Dungeons that are made by rule are played as well, a few of them, in
// envelopes of three shapes: the bot has to take every way of each, opening
// every door, and come out by its way out, a portal; and it must not be able
// to get back up any drop or through any door without its key, since the
// plan of a dungeon counts on those. Before that, the bot follows every path
// of each room piece by itself, out and back.

#include "bot/walker.h"
#include "physics/runtime.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/land.h"
#include "world/made_dungeon.h"
#include "world/pieces.h"
#include "world/position.h"
#include "world/room_pieces.h"

#include <array>
#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t kRollbackTicks = 8;
// Going back after every tick would cost eight more ticks for each one.
constexpr std::size_t kRollbackEvery = 3;
constexpr std::size_t kNewPartitionEvery = 300;
constexpr std::size_t kNewPartitionTicks = 120;

// The second dungeon is this many sectors east, up and south of the first.
constexpr world::Sector kFarAway(60'000, -5, -40'000);

constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

std::uint64_t hash_bytes(std::uint64_t hash, std::uint64_t value, unsigned byte_count) {
    for (unsigned i = 0; i < byte_count; ++i) {
        hash ^= (value >> (8U * i)) & 0xffU;
        hash *= kFnvPrime;
    }
    return hash;
}

// Somewhere to run: a dungeon, or a level in the land.
struct Site {
    world::Dungeon dungeon;
    // What makes the ground where the character goes, if the site's ground
    // is not all among its pieces.
    sim::Ground ground;
};

Site site_at(world::Cell base) {
    return {.dungeon = world::first_dungeon(base), .ground = {}};
}

// The made-up land, whose ground is made where the character is.
Site land_site() {
    world::Dungeon level = world::trial_land(world::Cell(6000, 0, 2000), 768, 4, 11);
    const world::Land land = level.land.value_or(world::Land{});
    return {
        .dungeon = std::move(level),
        .ground =
            [land = world::Land(land)](world::Cell chunk) {
                return sim::ChunkGround{
                    .pieces = world::land_ground(land, chunk.x, chunk.z, world::kChunkCells,
                                                 world::kChunkCells),
                    .faces = {},
                };
            },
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

// The reference run: what the bot did, and the state after each tick.
struct Journal {
    std::vector<sim::Input> inputs;
    std::vector<sim::Snapshot> snapshots; // snapshots[i] is the state before tick i
    std::vector<std::uint64_t> hashes;    // hashes[i] is the hash after tick i
    std::uint64_t laps = 0;
    std::size_t ticks_to_gold = 0; // zero if the bot never got there
    std::uint32_t falls = 0;
    world::Vec3 walked; // from the start to where the run ended
    // How many times the character went from one sector into another, which
    // is how many times the partition began to measure from somewhere new.
    std::uint32_t sectors_entered = 0;
};

// Counts a tick on which the character came to be in another sector.
void count_sector(Journal& journal, world::Sector& in, const sim::Partition& partition) {
    const world::Sector now = partition.character().feet.sector;
    if (now != in) {
        journal.sectors_entered += 1;
        in = now;
    }
}

// The run that the rest are held to, with these inputs and no bot.
Journal walked_run(const Site& site, std::size_t ticks) {
    Journal journal;
    sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground,
                             site.dungeon.portals, site.dungeon.locks);
    world::Sector in = partition.character().feet.sector;
    for (std::size_t tick = 0; tick < ticks; ++tick) {
        const sim::Input input = land_walk(tick);
        journal.inputs.push_back(input);
        journal.snapshots.push_back(partition.save());
        partition.step(input);
        journal.hashes.push_back(partition.hash());
        count_sector(journal, in, partition);
    }
    journal.falls = partition.falls();
    journal.walked = world::from_to(site.dungeon.start, partition.character().feet);
    return journal;
}

Journal reference_run(const Site& site, std::size_t ticks) {
    Journal journal;
    sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground,
                             site.dungeon.portals, site.dungeon.locks);
    bot::Walker walker(site.dungeon.circuit);
    world::Sector in = partition.character().feet.sector;
    for (std::size_t tick = 0; tick < ticks; ++tick) {
        const sim::Input input = walker.input(partition);
        journal.inputs.push_back(input);
        journal.snapshots.push_back(partition.save());
        partition.step(input);
        journal.hashes.push_back(partition.hash());
        count_sector(journal, in, partition);
        if (journal.ticks_to_gold == 0 && walker.places_reached() >= site.dungeon.places_to_gold) {
            journal.ticks_to_gold = tick + 1;
        }
    }
    journal.laps = walker.places_reached() / site.dungeon.circuit.size();
    journal.falls = partition.falls();
    return journal;
}

struct Mismatches {
    std::uint64_t count = 0;
    std::size_t first_tick = 0;
};

void compare(Mismatches& mismatches, const sim::Partition& partition, const Journal& journal,
             std::size_t tick) {
    if (partition.hash() != journal.hashes.at(tick)) {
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
                 "ersatsz-headless: %s: %" PRIu64 " ticks differ from the reference run, the "
                 "first at tick %zu\n",
                 what, mismatches.count, mismatches.first_tick);
    return false;
}

// The same inputs in the same dungeon somewhere else.
Mismatches far_away_run(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground,
                             site.dungeon.portals, site.dungeon.locks);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        partition.step(journal.inputs.at(tick));
        compare(mismatches, partition, journal, tick);
    }
    return mismatches;
}

// Every few ticks, goes back and replays the last eight.
Mismatches rollback_run(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground,
                             site.dungeon.portals, site.dungeon.locks);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        partition.step(journal.inputs.at(tick));
        compare(mismatches, partition, journal, tick);
        if (tick % kRollbackEvery != 0 || tick < kRollbackTicks) {
            continue;
        }
        const std::size_t back_to = tick + 1 - kRollbackTicks;
        if (!partition.restore(journal.snapshots.at(back_to))) {
            mismatches.count += 1;
            continue;
        }
        for (std::size_t replayed = back_to; replayed <= tick; ++replayed) {
            partition.step(journal.inputs.at(replayed));
            compare(mismatches, partition, journal, replayed);
        }
    }
    return mismatches;
}

// Loads snapshots into partitions that have never run.
Mismatches new_partition_run(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    for (std::size_t from = kNewPartitionEvery; from < journal.inputs.size();
         from += kNewPartitionEvery) {
        sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground,
                                 site.dungeon.portals, site.dungeon.locks);
        if (!partition.restore(journal.snapshots.at(from))) {
            mismatches.count += 1;
            continue;
        }
        const std::size_t until = std::min(from + kNewPartitionTicks, journal.inputs.size());
        for (std::size_t tick = from; tick < until; ++tick) {
            partition.step(journal.inputs.at(tick));
            compare(mismatches, partition, journal, tick);
        }
    }
    return mismatches;
}

// The ticks of a run on which what the character holds, has opened or has
// gone through changed.
std::vector<std::size_t> event_ticks(const Journal& journal) {
    std::vector<std::size_t> ticks;
    for (std::size_t tick = 0; tick + 1 < journal.snapshots.size(); ++tick) {
        const sim::Controller& before = journal.snapshots.at(tick).controller;
        const sim::Controller& after = journal.snapshots.at(tick + 1).controller;
        if (before.keys != after.keys || before.doors != after.doors ||
            before.portals != after.portals) {
            ticks.push_back(tick);
        }
    }
    return ticks;
}

// Loads the snapshot from a second before each of some ticks into a
// partition that has never run, and steps on from there across the tick and
// a second past it.
Mismatches new_partition_run_across(const Site& site, const Journal& journal,
                                    const std::vector<std::size_t>& ticks) {
    constexpr std::size_t kEitherSide = 60;
    Mismatches mismatches;
    for (const std::size_t event : ticks) {
        const std::size_t from = event > kEitherSide ? event - kEitherSide : 0;
        sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground,
                                 site.dungeon.portals, site.dungeon.locks);
        if (!partition.restore(journal.snapshots.at(from))) {
            mismatches.count += 1;
            continue;
        }
        const std::size_t until = std::min(event + kEitherSide, journal.inputs.size());
        for (std::size_t tick = from; tick < until; ++tick) {
            partition.step(journal.inputs.at(tick));
            compare(mismatches, partition, journal, tick);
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
        world::Turn{.x = 0, .y = 1, .z = 0, .w = 3},
        world::Turn{.x = 1, .y = 3, .z = 0, .w = 12},
    };
    for (const world::Turn turn : turns) {
        const world::Piece slab = {
            .shape = world::Shape::Box,
            .surface = world::Surface::Stone,
            .high = world::Side::East,
            .at = world::moved(world::position_of(world::Cell(40'001, 37, -30'003)),
                               {0.3F, 0.1F, 0.17F}),
            .turn = turn,
            .size = {6.0F, 1.0F, 6.0F},
            .tops = {},
        };
        const world::Position top = world::moved(slab.at, world::placed(slab, {3.0F, 1.0F, 3.0F}));
        sim::Partition partition({slab}, world::moved(top, {0.0F, 1.5F, 0.0F}));
        for (int tick = 0; tick < 180; ++tick) {
            partition.step({});
        }
        const sim::CharacterView stood = partition.character();
        const bool on_top = stood.on_ground &&
                            world::inside(slab, world::moved(stood.feet, {0.0F, -0.1F, 0.0F})) &&
                            !world::inside(slab, world::moved(stood.feet, {0.0F, 0.05F, 0.0F}));
        if (!on_top) {
            std::fprintf(stderr,
                         "ersatsz-headless: the character did not come to rest on a slab turned "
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
// How long the run that is replayed across a portal goes on for: long enough
// to get round the dungeon it is in and out of it.
constexpr std::size_t kPortalTicks = std::size_t{60} * 60 * 2;

// How a bot got on that was put at a start and given places to walk to.
struct Walked {
    // Whether it got to the last of them in the ticks it had, without
    // falling out of the world.
    bool round = false;
    // How many times it went through a portal, and which doors it opened.
    std::uint32_t portals = 0;
    std::uint32_t doors = 0;
};

Walked walk(const world::Dungeon& dungeon, const world::Position& start,
            const std::vector<world::Position>& places, std::size_t ticks) {
    sim::Partition partition(dungeon.pieces, start, {}, dungeon.portals, dungeon.locks);
    bot::Walker walker(places);
    for (std::size_t tick = 0; tick < ticks && walker.places_reached() < places.size(); ++tick) {
        partition.step(walker.input(partition));
    }
    return {
        .round = walker.places_reached() >= places.size() && partition.falls() == 0,
        .portals = partition.portals(),
        .doors = partition.doors(),
    };
}

// Whether a dungeon made by rule can be played as its plan says: every way
// of it can be taken, with the key for every door picked up before it is
// come to, the last of them to the way out, which puts the bot back where it
// began; no drop can be climbed; and no door can be got through without its
// key. Counts its drops and doors.
bool plays(const world::MadeDungeon& made, const char* what, std::uint64_t seed, std::size_t& drops,
           std::size_t& doors) {
    bool good = true;
    const world::Dungeon& dungeon = made.dungeon;
    const Walked round = walk(dungeon, dungeon.start, dungeon.circuit, kMadeTicks);
    const std::uint32_t every_door = (1U << dungeon.locks.size()) - 1U;
    if (!round.round || round.portals != 1 || round.doors != every_door) {
        std::fprintf(stderr,
                     "ersatsz-headless: the bot did not get round the %s made from seed %" PRIu64
                     " and out by its way out\n",
                     what, seed);
        good = false;
    }
    for (const std::array<world::Position, 2>& drop : made.drops) {
        drops += 1;
        if (walk(dungeon, drop.at(1), {drop.at(1), drop.at(0)}, kClimbTicks).round) {
            std::fprintf(stderr,
                         "ersatsz-headless: the bot climbed a drop in the %s made from seed "
                         "%" PRIu64 "\n",
                         what, seed);
            good = false;
        }
    }
    for (const std::array<world::Position, 2>& door : made.doors) {
        doors += 1;
        if (walk(dungeon, door.at(0), {door.at(0), door.at(1)}, kClimbTicks).round) {
            std::fprintf(stderr,
                         "ersatsz-headless: the bot got through a door without its key in the %s "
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
    const std::vector<world::Dungeon> trials = world::room_piece_trials(world::kFirstDungeonBase);
    for (std::size_t piece = 0; piece < trials.size(); ++piece) {
        const world::Dungeon& trial = trials.at(piece);
        if (!walk(trial, trial.start, trial.circuit, kMadeTicks).round) {
            const std::string name(world::room_pieces().at(piece).name);
            std::fprintf(stderr,
                         "ersatsz-headless: the bot did not get round the room piece called %s\n",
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
        good = plays(world::made_dungeon(seed, world::made_envelope(world::kFirstDungeonBase)),
                     "dungeon", seed, drops, doors) &&
               good;
    }
    const world::Box shaft = {
        .low = world::kFirstDungeonBase,
        .size = {2 * world::kColumnCells, 16 * world::kFloorCells, 2 * world::kColumnCells},
    };
    const world::Box gallery = {
        .low = world::kFirstDungeonBase,
        .size = {8 * world::kColumnCells, 5 * world::kFloorCells, 2 * world::kColumnCells},
    };
    for (std::uint64_t seed = 1; seed <= kOtherShapes; ++seed) {
        good = plays(world::made_dungeon(seed, shaft), "shaft", seed, drops, doors) && good;
        good = plays(world::made_dungeon(seed, gallery), "gallery", seed, drops, doors) && good;
    }
    std::printf("ersatsz-headless: %zu room pieces, %" PRIu64
                " dungeons made by rule, %zu drops and %zu locked doors in them\n",
                world::room_pieces().size(), kMadeDungeons + (2 * kOtherShapes), drops, doors);
    return good;
}

int run(std::size_t ticks) {
    const physics::Runtime runtime;
    const Site here = site_at(world::kFirstDungeonBase);
    const Site far_away = site_at(world::kFirstDungeonBase + world::first_cell(kFarAway));

    const Journal journal = reference_run(here, ticks);
    bool good = report("in another part of the world", far_away_run(far_away, journal));
    good = report("going back and replaying", rollback_run(here, journal)) && good;
    good = report("loading into a new partition", new_partition_run(here, journal)) && good;

    // Across the land, the ground comes and goes as the character does. A
    // run that goes back, or that starts from a snapshot, has to find the
    // same ground under it as the run that walked straight there.
    const Site land = land_site();
    const Journal walk = walked_run(land, kLandTicks);
    good = report("across the land, going back and replaying", rollback_run(land, walk)) && good;
    good = report("across the land, loading into a new partition", new_partition_run(land, walk)) &&
           good;

    std::uint64_t sum = kFnvOffset;
    for (const Journal* run : {&journal, &walk}) {
        for (const std::uint64_t value : run->hashes) {
            sum = hash_bytes(sum, value, 8);
        }
    }
    const double across =
        std::hypot(static_cast<double>(walk.walked.x), static_cast<double>(walk.walked.z));
    std::printf("ersatsz-headless: %zu ticks, the gold after %zu, %" PRIu64
                " laps of the dungeon, into another sector %" PRIu32 " times, %" PRIu32
                " falls; %.0f m across the land, into another sector %" PRIu32 " times, %" PRIu32
                " falls; checksum %016" PRIx64 "\n",
                ticks, journal.ticks_to_gold, journal.laps, journal.sectors_entered, journal.falls,
                across, walk.sectors_entered, walk.falls, sum);
    // Both runs have to cross from sector to sector, or they would not show
    // that a partition can measure from somewhere new.
    if (journal.sectors_entered == 0 || walk.sectors_entered == 0) {
        std::fprintf(stderr, "ersatsz-headless: a run stayed in one sector\n");
        good = false;
    }
    if (walk.falls != 0 || across < 60.0) {
        std::fprintf(stderr, "ersatsz-headless: the walk across the land went wrong\n");
        good = false;
    }
    if (journal.laps == 0) {
        std::fprintf(stderr, "ersatsz-headless: the bot did not get round the dungeon\n");
        good = false;
    }
    good = stands_on_turned() && good;
    good = plays_made_dungeons() && good;

    // With a key picked up, a door opened and a portal gone through, in the
    // first dungeon made by rule that has a locked door. A run that goes
    // back over the ticks those happen on, or that starts from a snapshot on
    // either side of them, has to come out the same.
    std::uint64_t seed = 1;
    while (world::made_dungeon(seed, world::made_envelope(world::kFirstDungeonBase))
               .dungeon.locks.empty()) {
        seed += 1;
    }
    const Site made = {
        .dungeon =
            world::made_dungeon(seed, world::made_envelope(world::kFirstDungeonBase)).dungeon,
        .ground = {},
    };
    const Journal out = reference_run(made, kPortalTicks);
    good = report("with a door and a portal, going back and replaying", rollback_run(made, out)) &&
           good;
    good = report("with a door and a portal, loading into a new partition",
                  new_partition_run(made, out)) &&
           good;
    // The snapshots that takes are wherever they fall. These are from just
    // before the key is picked up, the door opened and the portal gone
    // through.
    const std::vector<std::size_t> events = event_ticks(out);
    good = report("across a key, a door and a portal, loading into a new partition",
                  new_partition_run_across(made, out, events)) &&
           good;
    if (events.size() < 3) {
        std::fprintf(stderr, "ersatsz-headless: the run with a door and a portal had no key, "
                             "door and portal in it\n");
        good = false;
    }
    if (out.laps == 0) {
        std::fprintf(stderr,
                     "ersatsz-headless: the run with a door and a portal did not get round\n");
        good = false;
    }
    return good ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 3600);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-headless: %s\n", error.what());
        return 1;
    }
}
