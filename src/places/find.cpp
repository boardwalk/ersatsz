#include "places/find.h"

#include "chance/chance.h"
#include "land/land.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <vector>

namespace places {

namespace {

// Everything here is in cells, or in steps for heights of the ground.

// A room's corner is on the corners of blocks of this many cells.
constexpr std::int32_t kAlign = 8;
// How many rings are looked at, and how many places on each.
constexpr std::int32_t kRings = 4;
constexpr std::int32_t kAround = 16;
// How far apart the ground of a room is looked at.
constexpr std::int32_t kEvery = 32;
// Things are kept this far apart: 8 m.
constexpr std::int32_t kApart = 16;

// Whether a room is clear of something, seen from above.
bool clear_of(const world::Box& room, const world::Box& taken) {
    return room.low.x - kApart >= taken.low.x + taken.size.x ||
           taken.low.x >= room.low.x + room.size.x + kApart ||
           room.low.z - kApart >= taken.low.z + taken.size.z ||
           taken.low.z >= room.low.z + room.size.z + kApart;
}

// The room over a rectangle, if its ground is as level as is wanted.
std::optional<Room> room_over(const world::Land& land, const world::Box& over,
                              std::int32_t uneven) {
    Room room{.over = over};
    bool first = true;
    for (std::int32_t x = 0; x < over.size.x + kEvery; x += kEvery) {
        for (std::int32_t z = 0; z < over.size.z + kEvery; z += kEvery) {
            const std::int32_t height =
                land::land_top(land, world::position_of({over.low.x + std::min(x, over.size.x), 0,
                                                         over.low.z + std::min(z, over.size.z)}));
            room.low = first ? height : std::min(room.low, height);
            room.high = first ? height : std::max(room.high, height);
            first = false;
            if (room.high - room.low > uneven) {
                return std::nullopt;
            }
        }
    }
    return room;
}

} // namespace

std::vector<Room> find(const world::Land& land, const Wanted& wanted,
                       const std::vector<world::Box>& taken) {
    std::vector<Room> rooms;
    if (land.map == nullptr) {
        return rooms;
    }
    const auto aligned = [](std::int32_t at) { return world::floor_divide(at, kAlign) * kAlign; };
    for (std::int32_t ring = 0; ring < kRings; ++ring) {
        const std::int32_t off =
            wanted.nearest + (((wanted.furthest - wanted.nearest) * ring) / (kRings - 1));
        for (std::int32_t around = 0; around < kAround; ++around) {
            const double turn = 2.0 * std::numbers::pi * around / kAround;
            const auto east = static_cast<std::int32_t>(std::lround(off * std::cos(turn)));
            const auto south = static_cast<std::int32_t>(std::lround(off * std::sin(turn)));
            const world::Box over = {
                .low =
                    {
                        aligned(wanted.from.x + east - (wanted.size.x / 2)),
                        0,
                        aligned(wanted.from.z + south - (wanted.size.z / 2)),
                    },
                .size = {wanted.size.x, 0, wanted.size.z},
            };
            if (!std::ranges::all_of(taken,
                                     [&](const world::Box& box) { return clear_of(over, box); })) {
                continue;
            }
            if (const std::optional<Room> room = room_over(land, over, wanted.uneven)) {
                rooms.push_back(*room);
            }
        }
    }
    const auto chance = [](const Room& room) {
        return chance::scrambled(
            (std::uint64_t{static_cast<std::uint32_t>(room.over.low.x)} << 32U) |
            static_cast<std::uint32_t>(room.over.low.z));
    };
    std::ranges::sort(rooms, [&chance](const Room& a, const Room& b) {
        const std::int32_t a_uneven = a.high - a.low;
        const std::int32_t b_uneven = b.high - b.low;
        return a_uneven != b_uneven ? a_uneven < b_uneven : chance(a) < chance(b);
    });
    return rooms;
}

} // namespace places
