#include "places/trail.h"

#include "land/land.h"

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

// Feet that go further than this from where they came, in cells, have gone
// somewhere new: 20 m.
constexpr std::int64_t kTrailStep = 40;
// Something stands out if it stands at least this high in view, in
// radians: one degree, about 24 pixels at 1080 lines with the camera's
// usual view of 46 degrees from top to bottom.
constexpr float kStandsOut = std::numbers::pi_v<float> / 180.0F;
// What was seen counts for half as much every this many seconds of play
// since: an hour. Long enough ago, it is forgotten.
constexpr float kHalfLife = 60.0F * 60.0F;
constexpr std::uint32_t kForgotten = 8 * 60 * 60;
// Being somewhere now counts for this many seconds there.
constexpr float kNow = 100'000.0F;
// Feet this far under the ground, in metres, are in a dungeon or a cutting,
// and see none of the land.
constexpr float kUnderground = 2.0F;

// Where a player stayed is gone by to this many cells, seen from above, and
// this many up and down: 64 m and 8 m. Stays in the same such place count
// together.
constexpr std::int32_t kSamePlace = 128;
constexpr std::int32_t kSameLevel = 16;
// The ground on the way to what is looked at is looked at this far apart,
// in cells: 32 m. It is the ground as it is stood on: bigger blocks leave
// small valleys out, and whoever is in one would be under the ground.
constexpr std::int32_t kLookEvery = 64;

// How high the ground is at a cell's corner, in metres.
float ground_metres(const world::Land& land, std::int32_t x, std::int32_t z) {
    return static_cast<float>(land::land_height(land, x, z, land.block)) /
           static_cast<float>(world::kStepsPerMetre);
}

} // namespace

void walked(Trail& trail, const world::Position& feet) {
    const world::Cell at = cell_of(feet);
    trail.seconds_played += 1;
    if (!trail.stays.empty()) {
        Stay& last = trail.stays.back();
        const std::int64_t x = at.x - last.at.x;
        const std::int64_t y = at.y - last.at.y;
        const std::int64_t z = at.z - last.at.z;
        if ((x * x) + (y * y) + (z * z) <= kTrailStep * kTrailStep) {
            last.seconds += 1;
            return;
        }
    }
    trail.stays.push_back({.at = at, .arrival_seconds = trail.seconds_played - 1, .seconds = 1});
}

bool in_sight(const world::Land& land, world::Cell from, float eye, world::Cell to) {
    const float height = static_cast<float>(to.y) * world::kCellSize;
    const auto dx = static_cast<float>(to.x - from.x);
    const auto dz = static_cast<float>(to.z - from.z);
    const float far = std::sqrt((dx * dx) + (dz * dz));
    // Short of what is looked at itself.
    const int looks = static_cast<int>(std::ceil(far / static_cast<float>(kLookEvery)));
    for (int look = 1; look < looks; ++look) {
        const float share = static_cast<float>(look) / static_cast<float>(looks);
        const world::Cell over = {from.x + static_cast<std::int32_t>(std::lround(dx * share)), 0,
                                  from.z + static_cast<std::int32_t>(std::lround(dz * share))};
        if (eye + ((height - eye) * share) < ground_metres(land, over.x, over.z) + 0.5F) {
            return false;
        }
    }
    return true;
}

void remember(Remembered& remembered, const Trail& trail, world::Cell near, std::int32_t reach) {
    std::map<std::array<std::int32_t, 3>, Seen> places;
    for (const Stay& stay : trail.stays) {
        const std::uint32_t ago = trail.seconds_played - (stay.arrival_seconds + stay.seconds);
        if (ago <= kForgotten && std::abs(stay.at.x - near.x) <= reach &&
            std::abs(stay.at.z - near.z) <= reach) {
            const float worth = std::exp2(-static_cast<float>(ago) / kHalfLife);
            const std::array<std::int32_t, 3> place = {
                world::floor_divide(stay.at.x, kSamePlace),
                world::floor_divide(stay.at.y, kSameLevel),
                world::floor_divide(stay.at.z, kSamePlace),
            };
            Seen& seen = places.try_emplace(place, Seen{.at = stay.at}).first->second;
            seen.seconds += static_cast<float>(stay.seconds) * worth;
        }
    }
    for (const auto& [place, seen] : places) {
        remembered.push_back(seen);
    }
}

void remember_now(Remembered& remembered, const world::Position& feet) {
    remembered.push_back({.at = cell_of(feet), .seconds = kNow});
}

float noticed(const world::Land& land, const Remembered& remembered, world::Cell top,
              std::int32_t high) {
    // How far off it stands out, in cells.
    const float within = std::min(static_cast<float>(high) / std::tan(kStandsOut),
                                  static_cast<float>(kStandsOutWithin));
    float seconds = 0.0F;
    for (const Seen& seen : remembered) {
        const auto dx = static_cast<float>(top.x - seen.at.x);
        const auto dz = static_cast<float>(top.z - seen.at.z);
        if (std::hypot(dx, dz) > within) {
            continue;
        }
        const float feet = static_cast<float>(seen.at.y) * world::kCellSize;
        if (feet < ground_metres(land, seen.at.x, seen.at.z) - kUnderground ||
            !in_sight(land, seen.at, feet + kEye, top)) {
            continue;
        }
        seconds += seen.seconds;
    }
    return seconds;
}

} // namespace places
