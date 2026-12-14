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
// The bot must also get round the dungeon at least once, which proves that
// every jump on its way can be made and every ramp walked.

#include "bot/walker.h"
#include "physics/runtime.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/land.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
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
            [land](world::Cell chunk) {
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
    sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground);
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
    sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground);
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
    sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        partition.step(journal.inputs.at(tick));
        compare(mismatches, partition, journal, tick);
    }
    return mismatches;
}

// Every few ticks, goes back and replays the last eight.
Mismatches rollback_run(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground);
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
        sim::Partition partition(site.dungeon.pieces, site.dungeon.start, site.ground);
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
