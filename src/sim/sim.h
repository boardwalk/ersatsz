#pragma once

#include <cstdint>

// The simulation: all shared game state, and the one function that changes it.
// Nothing under src/sim may include platform, rendering or SDL headers; the
// build does not even put them on its include path.
//
// What is here now is a placeholder that gives the build something to prove:
// that the same inputs produce the same bits on every machine.
namespace sim {

struct Input {
    std::uint32_t buttons = 0;
};

struct World {
    std::uint64_t tick = 0;
    float phase = 0.0F;
};

// Advances the world by one tick.
void step(World& world, const Input& input);

// A hash of the whole state. Two machines that agree on this agree on the world.
std::uint64_t checksum(const World& world);

} // namespace sim
