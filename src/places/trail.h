#pragma once

#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <limits>
#include <vector>

// Records where players have been, and measures what they would notice.
// docs/world.md explains how.
namespace places {

// Somewhere that a player stayed close to. Times are in seconds of their play.
struct Stay {
    world::Cell at;
    std::uint32_t arrival_seconds = 0;
    std::uint32_t seconds = 0;
};

struct Trail {
    std::uint32_t seconds_played = 0;
    std::vector<Stay> stays;
};

constexpr float kEyeHeight = 1.6F;

// In cells.
constexpr std::int32_t kMaxNoticeDistance = 8000;

// Call once for each second of play.
void add_to_trail(Trail& trail, const world::Position& feet);

// Checks if the ground blocks the view. `eye_height` is in metres.
[[nodiscard]] bool is_in_sight(const world::Land& land, world::Cell from, float eye_height,
                               world::Cell to);

// `seconds` counts for less if it was long ago.
struct Viewpoint {
    world::Cell at;
    float seconds = 0.0F;
};
using Viewpoints = std::vector<Viewpoint>;

// Adds the stays within `max_distance` of `center`, and combines those that
// are close together.
void add_viewpoints(Viewpoints& viewpoints, const Trail& trail, world::Cell center,
                    std::int32_t max_distance);
void add_current_viewpoint(Viewpoints& viewpoints, const world::Position& feet);

// `height` is how far `top` is above the ground. Both are in cells. Stops adding up once the
// result is more than `most`.
[[nodiscard]] float get_noticed_seconds(const world::Land& land, const Viewpoints& viewpoints,
                                        world::Cell top, std::int32_t height,
                                        float most = std::numeric_limits<float>::infinity());

} // namespace places
