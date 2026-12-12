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
#include "world/position.h"

#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <vector>

namespace {

constexpr std::size_t kRollbackTicks = 8;
// Going back after every tick would cost eight more ticks for each one.
constexpr std::size_t kRollbackEvery = 3;
constexpr std::size_t kNewPartitionEvery = 300;
constexpr std::size_t kNewPartitionTicks = 120;

// The second dungeon is this many sectors east, up and south of the first.
constexpr world::Sector kFarAway(700'000, -5, 900'000);

constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

std::uint64_t hash_bytes(std::uint64_t hash, std::uint64_t value, unsigned byte_count) {
    for (unsigned i = 0; i < byte_count; ++i) {
        hash ^= (value >> (8U * i)) & 0xffU;
        hash *= kFnvPrime;
    }
    return hash;
}

// A dungeon and the origin its partition measures from: the sector below the
// one the dungeon's base is in.
struct Site {
    world::Dungeon dungeon;
    world::Sector origin;
};

Site site_at(world::Cell base) {
    world::Sector origin = world::sector_of(base);
    origin.y -= 1;
    return {.dungeon = world::first_dungeon(base), .origin = origin};
}

// The reference run: what the bot did, and the state after each tick.
struct Journal {
    std::vector<sim::Input> inputs;
    std::vector<sim::Snapshot> snapshots; // snapshots[i] is the state before tick i
    std::vector<std::uint64_t> hashes;    // hashes[i] is the hash after tick i
    std::uint64_t laps = 0;
    std::size_t ticks_to_gold = 0; // zero if the bot never got there
    std::uint32_t falls = 0;
};

Journal reference_run(const Site& site, std::size_t ticks) {
    Journal journal;
    sim::Partition partition(site.dungeon.pieces, site.origin, site.dungeon.start);
    bot::Walker walker(site.dungeon.circuit);
    for (std::size_t tick = 0; tick < ticks; ++tick) {
        const sim::Input input = walker.input(partition);
        journal.inputs.push_back(input);
        journal.snapshots.push_back(partition.save());
        partition.step(input);
        journal.hashes.push_back(partition.hash());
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
    sim::Partition partition(site.dungeon.pieces, site.origin, site.dungeon.start);
    for (std::size_t tick = 0; tick < journal.inputs.size(); ++tick) {
        partition.step(journal.inputs.at(tick));
        compare(mismatches, partition, journal, tick);
    }
    return mismatches;
}

// Every few ticks, goes back and replays the last eight.
Mismatches rollback_run(const Site& site, const Journal& journal) {
    Mismatches mismatches;
    sim::Partition partition(site.dungeon.pieces, site.origin, site.dungeon.start);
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
        sim::Partition partition(site.dungeon.pieces, site.origin, site.dungeon.start);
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

int run(std::size_t ticks) {
    const physics::Runtime runtime;
    const Site here = site_at(world::kFirstDungeonBase);
    const Site far_away = site_at(world::kFirstDungeonBase + world::first_cell(kFarAway));

    const Journal journal = reference_run(here, ticks);
    bool good = report("in another part of the world", far_away_run(far_away, journal));
    good = report("going back and replaying", rollback_run(here, journal)) && good;
    good = report("loading into a new partition", new_partition_run(here, journal)) && good;

    std::uint64_t sum = kFnvOffset;
    for (const std::uint64_t value : journal.hashes) {
        sum = hash_bytes(sum, value, 8);
    }
    std::printf("ersatsz-headless: %zu ticks, the gold after %zu, %" PRIu64
                " laps of the dungeon, %" PRIu32 " falls, checksum %016" PRIx64 "\n",
                ticks, journal.ticks_to_gold, journal.laps, journal.falls, sum);
    if (journal.laps == 0) {
        std::fprintf(stderr, "ersatsz-headless: the bot did not get round the dungeon\n");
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
