#pragma once

#include "interface/objects.h"
#include "render/scene.h"
#include "sim/sim.h"

#include <string_view>
#include <vector>

// Shows the world to the interface's scripts: the values of objects, and where
// they are on the screen.
namespace client {

class Seat;
struct StageState;

[[nodiscard]] interface::ObjectValue read_object(const sim::Simulation& simulation,
                                                 sim::ObjectId object, std::string_view name);

// Neither has positions, which scripts could do nothing with.
[[nodiscard]] interface::ObjectValues read_object_values(const sim::Simulation& simulation,
                                                         sim::ObjectId object);
[[nodiscard]] sim::Values convert_to_sim(const interface::ObjectValues& values);

[[nodiscard]] std::vector<sim::ObjectId> find_held_objects(const sim::Simulation& simulation,
                                                           sim::ObjectId holder);

// See interface::ObjectSource. `pane` is the seat's part of the window. Finds nothing while
// the seat shows its map, and nothing that is only seen through a portal.
[[nodiscard]] std::vector<interface::ObjectInView> find_objects_in_view(const StageState& state,
                                                                        const Seat& seat,
                                                                        const render::Pane& pane,
                                                                        float reach, float aspect);

} // namespace client
