#pragma once

#include "sim/sim.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// Plays the game for tests and demonstrations: walks a list of places, round
// and round, jumping when the ground ahead ends or steps up. A place with a
// portal on it counts as reached when the portal has taken the character
// away, since it never gets to stand there. It uses whatever it comes to
// that can be used: keys, and the doors they open.
//
// It reads a character and asks the simulation where the ground is, and
// gives back the input a player would. It proves that a route can be travelled. It says nothing
// about how hard that is for a person.
namespace bot {

class Walker {
public:
    // The places must outlive the walker.
    explicit Walker(const std::vector<world::Position>& circuit);

    // The input for the next tick of the character `who` in a simulation.
    [[nodiscard]] sim::Input input(const sim::Simulation& simulation, sim::CharacterId who);

    // How many places it has reached so far.
    [[nodiscard]] std::uint64_t places_reached() const {
        return reached_;
    }

private:
    const std::vector<world::Position>& circuit_;
    std::size_t next_ = 0;
    std::uint64_t reached_ = 0;
    bool holding_jump_ = false;
    // How many portals the character had gone through when last looked at.
    std::uint32_t portals_ = 0;
};

} // namespace bot
