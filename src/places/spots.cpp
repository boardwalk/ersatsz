#include "places/spots.h"

#include "land/land.h"
#include "places/find.h"
#include "places/site.h"
#include "places/trail.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace places {

const Kind* kind_of(std::string_view name) {
    // The ground over all that a site takes up may rise and fall by 40 m.
    // Where its cutting goes is held to less: see site_in.
    static const std::array kinds = {
        Kind{
            .name = "dungeon",
            .room = room_for_site(),
            .uneven = 40 * world::kStepsPerMetre,
            .high = kTowerHigh,
            .from_west = true,
        },
    };
    const auto* const found = std::ranges::find(kinds, name, &Kind::name);
    return found != kinds.end() ? found : nullptr;
}

std::vector<Spot> Search::look() const {
    const std::int32_t ground = land::land_top(land, world::position_of({from.x, 0, from.z}));
    const float eye =
        (static_cast<float>(ground) / static_cast<float>(world::kStepsPerMetre)) + kEye;
    std::vector<Spot> spots;
    for (const Kind* kind : kinds) {
        const Wanted wanted{
            .from = from,
            .nearest = nearest,
            .furthest = furthest,
            .size = kind->room,
            .uneven = kind->uneven,
        };
        for (const Room& room : find(land, wanted, taken)) {
            const world::Cell top = {
                room.over.low.x + (room.over.size.x / 2),
                world::floor_divide(room.high, world::kStepsPerCell) + kind->high,
                room.over.low.z + (room.over.size.z / 2),
            };
            spots.push_back({
                .kind = kind,
                .room = room,
                .noticed = places::noticed(land, remembered, top, kind->high),
                .seen = in_sight(land, from, eye, top),
                .faces = !kind->from_west || top.x >= from.x,
            });
        }
    }
    return spots;
}

} // namespace places
