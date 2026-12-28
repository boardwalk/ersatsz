#pragma once

#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace land {

// Rise over run, about 38 degrees: well short of what the character can walk
// up. Paths go down any drop, since falls do no harm.
constexpr float kMaxSlope = 0.8F;
// In metres.
constexpr float kMaxStep = 0.5F;

// Finds a path over the corners of blocks, round `blocked` and the land's
// holes, that goes at most `reach` cells out of the way.
[[nodiscard]] std::optional<std::vector<world::Position>>
find_path(const world::Land& land, world::Cell from, world::Cell to,
          const std::vector<world::Area>& blocked, std::int32_t reach);

} // namespace land
