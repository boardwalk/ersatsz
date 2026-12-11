// The simulation with no window: what a server or a test runs.

#include "sim/sim.h"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    const std::uint64_t ticks = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 600;

    sim::World world;
    const sim::Input input;
    for (std::uint64_t i = 0; i < ticks; ++i) {
        sim::step(world, input);
    }

    std::printf("hello from ersatsz-headless: %" PRIu64 " ticks, checksum %016" PRIx64 "\n",
                world.tick, sim::checksum(world));
    return 0;
}
