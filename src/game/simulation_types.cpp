#include "game/simulation_types.h"

namespace game {

PartId get_part(const Simulation& simulation, Entity entity) {
    return simulation.get_character_column(entity);
}

} // namespace game
