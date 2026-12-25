#include "places/spots.h"

#include "land/land.h"
#include "places/rooms.h"
#include "places/site.h"
#include "places/trail.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace places {

const SiteKind* find_kind(std::string_view name) {
    static const std::vector<SiteKind> kinds = [] {
        std::vector<SiteKind> made;
        for (const std::string& kind : dungeon::get_kind_names()) {
            made.push_back({
                .name = kind,
                .room_size = get_site_room_size(kind),
                .max_unevenness = 40 * world::kStepsPerMetre,
                .height = kTowerHeight,
                .has_west_entrance = true,
            });
        }
        return made;
    }();
    const auto found = std::ranges::find(kinds, name, &SiteKind::name);
    return found != kinds.end() ? &*found : nullptr;
}

std::vector<Spot> SpotSearch::find_spots() const {
    const std::int32_t ground =
        land::get_ground_height(land, world::make_position({from.x, 0, from.z}));
    const float eye =
        (static_cast<float>(ground) / static_cast<float>(world::kStepsPerMetre)) + kEyeHeight;
    std::vector<Spot> spots;
    for (const SiteKind* kind : kinds) {
        const RoomQuery query{
            .from = from,
            .min_distance = min_distance,
            .max_distance = max_distance,
            .size = kind->room_size,
            .max_unevenness = kind->max_unevenness,
        };
        for (const Room& room : find_rooms(land, query, occupied)) {
            const world::Cell top = {
                room.area.low.x + (room.area.size.x / 2),
                world::divide_down(room.highest, world::kStepsPerCell) + kind->height,
                room.area.low.z + (room.area.size.z / 2),
            };
            spots.push_back({
                .kind = kind,
                .room = room,
                .noticed_seconds = places::get_noticed_seconds(land, viewpoints, top, kind->height),
                .is_in_sight = is_in_sight(land, from, eye, top),
                .is_facing = !kind->has_west_entrance || top.x >= from.x,
            });
        }
    }
    return spots;
}

} // namespace places
