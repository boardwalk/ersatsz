// Walking over the land of a map.
#pragma once

#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace land {

// A way on foot goes up no steeper than this, rise over run: about 38
// degrees, well short of what the character can walk up. It goes down any
// drop: nothing is hurt by a fall.
constexpr float kWayUp = 0.8F;
// A way may step up this far, in metres, as well as going up a slope.
constexpr float kStepUp = 0.5F;

// A way on foot over the land of a map from one cell to another, as places
// to walk to one after another: over the corners of its blocks, up no
// steeper than the ground can be walked and down any drop, round anything
// in `blocked` and the land's holes, the cells it goes from and to aside.
// Each place is on the ground. Nothing if there is none that keeps within
// `reach` cells of either end.
[[nodiscard]] std::optional<std::vector<world::Position>>
way_on_foot(const world::Land& land, world::Cell from, world::Cell to,
            const std::vector<world::Box>& blocked, std::int32_t reach);

} // namespace land
