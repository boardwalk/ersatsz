// Checks that Jolt can serve a simulation that is deterministic and can be
// rewound. It runs a small scene three ways and compares a hash of the whole
// state after every tick:
//
//   1. A reference run, stepped on several threads. Its hashes make the
//      checksum that `build.py check` compares with the recorded one, so every
//      machine and configuration has to agree on it.
//   2. A run on one thread that keeps going back eight ticks and replaying
//      them, as a client does when a late input arrives.
//   3. Snapshots loaded into brand new worlds and stepped on from there, as
//      when a game is loaded or a server sends a region.
//
// The scene is src/tumble: a room of static blocks, loose boxes and balls, and
// a character that walks and jumps among them. Bodies are created and destroyed
// while it runs, so rewinding has to undo and redo that too.

#include "tumble/world.h"

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <vector>

namespace {

using tumble::Snapshot;
using tumble::World;

constexpr std::uint32_t kTicks = 600;
constexpr std::uint32_t kRollbackTicks = 8;
// Going back after every tick would cost eight more ticks for each one.
constexpr std::uint32_t kRollbackEvery = 3;
constexpr std::uint32_t kNewWorldEvery = 75;
constexpr std::uint32_t kNewWorldTicks = 60;
constexpr int kThreads = 3;

constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

std::uint64_t hash_bytes(std::uint64_t hash, std::uint64_t value, unsigned byte_count) {
    for (unsigned i = 0; i < byte_count; ++i) {
        hash ^= (value >> (8U * i)) & 0xffU;
        hash *= kFnvPrime;
    }
    return hash;
}

struct Mismatches {
    std::uint64_t count = 0;
    std::uint32_t first_tick = 0;
};

void compare(Mismatches& mismatches, const World& world,
             const std::vector<std::uint64_t>& reference, std::uint32_t tick) {
    if (world.hash() != reference.at(tick)) {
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
                 "ersatsz-physicscheck: %s disagreed with the reference run on %" PRIu64
                 " ticks, first on tick %" PRIu32 "\n",
                 what, mismatches.count, mismatches.first_tick);
    return false;
}

// Returns whether every run agreed. The checksum is of the reference run.
bool run(std::uint64_t& checksum) {
    // The reference run.
    std::vector<std::uint64_t> reference(kTicks + 1);
    std::vector<Snapshot> snapshots(kTicks + 1);
    {
        World world(kThreads);
        world.build();
        for (std::uint32_t tick = 0; tick <= kTicks; ++tick) {
            if (tick > 0) {
                world.step(tick);
            }
            reference.at(tick) = world.hash();
            snapshots.at(tick) = world.save();
        }
    }
    checksum = kFnvOffset;
    for (const std::uint64_t value : reference) {
        checksum = hash_bytes(checksum, value, 8);
    }

    // Going back and replaying, on one thread.
    Mismatches rollback;
    {
        World world(1);
        world.build();
        for (std::uint32_t tick = 1; tick <= kTicks; ++tick) {
            world.step(tick);
            compare(rollback, world, reference, tick);
            if (tick < kRollbackTicks || tick % kRollbackEvery != 0) {
                continue;
            }
            const std::uint32_t back_to = tick - kRollbackTicks;
            if (!world.restore(snapshots.at(back_to))) {
                std::fprintf(stderr, "ersatsz-physicscheck: Jolt refused a snapshot\n");
                return false;
            }
            compare(rollback, world, reference, back_to);
            for (std::uint32_t replay = back_to + 1; replay <= tick; ++replay) {
                world.step(replay);
                compare(rollback, world, reference, replay);
            }
        }
    }

    // Loading snapshots into new worlds.
    Mismatches new_world;
    for (std::uint32_t from = 0; from + kNewWorldTicks <= kTicks; from += kNewWorldEvery) {
        World world(kThreads);
        if (!world.restore(snapshots.at(from))) {
            std::fprintf(stderr, "ersatsz-physicscheck: Jolt refused a snapshot\n");
            return false;
        }
        compare(new_world, world, reference, from);
        for (std::uint32_t tick = from + 1; tick <= from + kNewWorldTicks; ++tick) {
            world.step(tick);
            compare(new_world, world, reference, tick);
        }
    }

    const bool rollback_agreed = report("going back and replaying", rollback);
    const bool new_world_agreed = report("a snapshot loaded into a new world", new_world);
    return rollback_agreed && new_world_agreed;
}

int check() {
    const tumble::Runtime runtime;

    std::uint64_t checksum = 0;
    if (!run(checksum)) {
        return 1;
    }
    std::printf("ersatsz-physicscheck: %" PRIu32 " ticks, checksum %016" PRIx64 "\n", kTicks,
                checksum);
    return 0;
}

} // namespace

int main() {
    try {
        return check();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-physicscheck: %s\n", error.what());
        return 1;
    }
}
