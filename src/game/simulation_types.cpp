#include "game/simulation_types.h"

namespace game {

PartId get_part(const Simulation& simulation, Entity entity) {
    return get_column(simulation.get_objects().get_info(entity).position);
}

} // namespace game
