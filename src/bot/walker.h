#pragma once

#include "sim/sim.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// Plays the game for tests and demonstrations: walks a list of places, round
// and round, jumping when the ground ahead ends or steps up.
//
// It reads the character and asks the partition where the ground is, and
// gives back the input a player would. It proves that a route can be travelled. It says nothing
// about how hard that is for a person.
namespace bot {

class Walker {
public:
    // The places must outlive the walker.
    explicit Walker(const std::vector<world::Position>& circuit);

    // The input for the partition's next tick.
    [[nodiscard]] sim::Input input(const sim::Partition& partition);

    // How many places it has reached so far.
    [[nodiscard]] std::uint64_t places_reached() const {
        return reached_;
    }

private:
    const std::vector<world::Position>& circuit_;
    std::size_t next_ = 0;
    std::uint64_t reached_ = 0;
    bool holding_jump_ = false;
};

} // namespace bot
