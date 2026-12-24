#pragma once

#include "sim/sim.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// Walks a circuit for tests and demonstrations. It jumps over gaps and onto
// steps, and uses keys and doors. It shows that a route is possible, not that
// it is easy.
namespace bot {

class Walker {
public:
    // The circuit must outlive the walker.
    explicit Walker(const std::vector<world::Position>& circuit);

    [[nodiscard]] sim::Input choose_input(const sim::Simulation& simulation, sim::CharacterId who);

    [[nodiscard]] std::uint64_t count_places_reached() const {
        return reached_;
    }

private:
    const std::vector<world::Position>& circuit_;
    std::size_t next_ = 0;
    std::uint64_t reached_ = 0;
    bool holding_jump_ = false;
    bool holding_use_ = false;
    // To notice that a portal has moved the character.
    std::uint32_t portals_ = 0;
};

} // namespace bot
