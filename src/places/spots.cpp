#include "places/spots.h"

#include "land/land.h"
#include "land/walk.h"
#include "places/rooms.h"
#include "places/trail.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace places {

namespace {

// The distance that paths keep from obstacles.
constexpr std::int32_t kPathMargin = 2;
// Paths stay within this distance of their two ends.
constexpr std::int32_t kMaxDetour = 300;

world::Area add_margin(const world::Area& area) {
    return {
        .low = {area.low.x - kPathMargin, area.low.z - kPathMargin},
        .size = {area.size.x + (2 * kPathMargin), area.size.z + (2 * kPathMargin)},
    };
}

} // namespace

std::optional<Want> find_want(const dungeon::Generator& dungeons, std::string_view kind,
                              std::string_view plan) {
    const std::optional<dungeon::Claim> claim = dungeons.get_claim(kind, plan);
    if (!claim) {
        return std::nullopt;
    }
    return Want{.kind = std::string(kind), .plan = std::string(plan), .claim = *claim};
}

std::vector<Spot> SpotSearch::find_spots() const {
    const std::int32_t ground =
        land::get_ground_height(land, world::make_position({from.x, 0, from.z}));
    const float eye =
        (static_cast<float>(ground) / static_cast<float>(world::kStepsPerMetre)) + kEyeHeight;
    std::vector<Spot> spots;
    for (const Want& want : wants) {
        const std::int32_t height = want.claim.height;
        const RoomQuery query{
            .from = from,
            .min_distance = min_distance,
            .max_distance = max_distance,
            .size = want.claim.size,
            .max_unevenness = want.claim.max_unevenness * world::kStepsPerCell,
        };
        for (const Room& room : find_rooms(land, query, occupied)) {
            const world::Cell top = {
                room.area.low.x + (room.area.size.x / 2),
                world::divide_down(room.highest, world::kStepsPerCell) + height,
                room.area.low.z + (room.area.size.z / 2),
            };
            spots.push_back({
                .want = want,
                .room = room,
                .noticed_seconds = places::get_noticed_seconds(land, viewpoints, top, height,
                                                               most_noticed_seconds),
                .is_in_sight = is_in_sight(land, from, eye, top),
                .east = top.x - from.x,
            });
        }
    }
    return spots;
}

std::optional<std::vector<world::Position>> find_way(const world::Land& land, world::Cell from,
                                                     const dungeon::Outside& outside,
                                                     const std::vector<world::Area>& obstacles) {
    std::vector<world::Area> blocked;
    blocked.reserve(obstacles.size() + outside.blocked.size());
    for (const world::Area& obstacle : obstacles) {
        blocked.push_back(add_margin(obstacle));
    }
    for (const world::Area& obstacle : outside.blocked) {
        blocked.push_back(add_margin(obstacle));
    }
    const world::Cell entrance = get_cell(outside.entrance);
    std::optional<std::vector<world::Position>> path =
        land::find_path(land, from, {entrance.x, 0, entrance.z}, blocked, kMaxDetour);
    if (!path) {
        return std::nullopt;
    }
    if (!path->empty()) {
        // The path ends at the corner of a block, which could be below a wall there.
        const world::Vec3 last = get_offset(path->back(), outside.entrance);
        if (last.y > (land::kMaxSlope * std::hypot(last.x, last.z)) + land::kMaxStep) {
            return std::nullopt;
        }
    }
    path->push_back(outside.entrance);
    return path;
}

} // namespace places
