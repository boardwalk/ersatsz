#include "places/trail.h"

#include "land/map_land.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <numbers>
#include <vector>

namespace places {

namespace {

// In cells.
constexpr std::int64_t kNewStayDistance = 40;
// One degree: about 24 pixels at 1080p.
constexpr float kMinNoticeAngle = std::numbers::pi_v<float> / 180.0F;
// In seconds of play.
constexpr float kHalfLife = 60.0F * 60.0F;
constexpr std::uint32_t kMemorySeconds = 8 * 60 * 60;
constexpr float kCurrentSeconds = 100'000.0F;
// Feet this many metres below the ground are in a dungeon or a cutting.
constexpr float kUndergroundDepth = 2.0F;

// Stays in the same box of this size, in cells, are combined.
constexpr std::int32_t kGroupWidth = 128;
constexpr std::int32_t kGroupHeight = 16;
// The ground is checked this far apart, in cells.
constexpr std::int32_t kSightStep = 64;

float get_ground_height(const world::Land& land, std::int32_t x, std::int32_t z) {
    const land::MapLand& map = *land.map;
    return static_cast<float>(map.get_height(x, z, land.block_size)) /
           static_cast<float>(world::kStepsPerMetre);
}

} // namespace

void add_to_trail(Trail& trail, const world::Position& feet) {
    const world::Cell cell = get_cell(feet);
    trail.seconds_played += 1;
    if (!trail.stays.empty()) {
        Stay& last = trail.stays.back();
        const std::int64_t x = cell.x - last.at.x;
        const std::int64_t y = cell.y - last.at.y;
        const std::int64_t z = cell.z - last.at.z;
        if ((x * x) + (y * y) + (z * z) <= kNewStayDistance * kNewStayDistance) {
            last.seconds += 1;
            return;
        }
    }
    trail.stays.push_back({.at = cell, .arrival_seconds = trail.seconds_played - 1, .seconds = 1});
    // Older stays are never looked at again.
    std::erase_if(trail.stays, [&](const Stay& stay) {
        return trail.seconds_played - (stay.arrival_seconds + stay.seconds) > kMemorySeconds;
    });
}

bool is_in_sight(const world::Land& land, world::Cell from, float eye_height, world::Cell to) {
    const float target_height = static_cast<float>(to.y) * world::kCellSize;
    const auto dx = static_cast<float>(to.x - from.x);
    const auto dz = static_cast<float>(to.z - from.z);
    const float distance = std::sqrt((dx * dx) + (dz * dz));
    const int steps = static_cast<int>(std::ceil(distance / static_cast<float>(kSightStep)));
    for (int step = 1; step < steps; ++step) {
        const float fraction = static_cast<float>(step) / static_cast<float>(steps);
        const world::Cell cell = {from.x + static_cast<std::int32_t>(std::lround(dx * fraction)), 0,
                                  from.z + static_cast<std::int32_t>(std::lround(dz * fraction))};
        if (eye_height + ((target_height - eye_height) * fraction) <
            get_ground_height(land, cell.x, cell.z) + 0.5F) {
            return false;
        }
    }
    return true;
}

void add_viewpoints(Viewpoints& viewpoints, const Trail& trail, world::Cell center,
                    std::int32_t max_distance) {
    std::map<std::array<std::int32_t, 3>, Viewpoint> groups;
    for (const Stay& stay : trail.stays) {
        const std::uint32_t age = trail.seconds_played - (stay.arrival_seconds + stay.seconds);
        if (age <= kMemorySeconds && std::abs(stay.at.x - center.x) <= max_distance &&
            std::abs(stay.at.z - center.z) <= max_distance) {
            const float weight = std::exp2(-static_cast<float>(age) / kHalfLife);
            const std::array<std::int32_t, 3> group = {
                world::divide_down(stay.at.x, kGroupWidth),
                world::divide_down(stay.at.y, kGroupHeight),
                world::divide_down(stay.at.z, kGroupWidth),
            };
            Viewpoint& viewpoint =
                groups.try_emplace(group, Viewpoint{.at = stay.at}).first->second;
            viewpoint.seconds += static_cast<float>(stay.seconds) * weight;
        }
    }
    for (const auto& [group, viewpoint] : groups) {
        viewpoints.push_back(viewpoint);
    }
}

void add_current_viewpoint(Viewpoints& viewpoints, const world::Position& feet) {
    viewpoints.push_back({.at = get_cell(feet), .seconds = kCurrentSeconds});
}

float get_noticed_seconds(const world::Land& land, const Viewpoints& viewpoints, world::Cell top,
                          std::int32_t height, float most) {
    const float max_distance = std::min(static_cast<float>(height) / std::tan(kMinNoticeAngle),
                                        static_cast<float>(kMaxNoticeDistance));
    float seconds = 0.0F;
    for (const Viewpoint& viewpoint : viewpoints) {
        const auto dx = static_cast<float>(top.x - viewpoint.at.x);
        const auto dz = static_cast<float>(top.z - viewpoint.at.z);
        if (std::hypot(dx, dz) > max_distance) {
            continue;
        }
        const float feet = static_cast<float>(viewpoint.at.y) * world::kCellSize;
        if (feet < get_ground_height(land, viewpoint.at.x, viewpoint.at.z) - kUndergroundDepth ||
            !is_in_sight(land, viewpoint.at, feet + kEyeHeight, top)) {
            continue;
        }
        seconds += viewpoint.seconds;
        if (seconds > most) {
            break;
        }
    }
    return seconds;
}

} // namespace places
