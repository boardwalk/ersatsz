#include "places/rooms.h"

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

// Rooms start on the corners of blocks of this many cells.
constexpr std::int32_t kAlign = 8;
constexpr std::int32_t kRings = 4;
constexpr std::int32_t kRoomsPerRing = 16;
// The ground is measured this far apart, in cells.
constexpr std::int32_t kSampleStep = 32;

bool is_clear(const world::Box& room, const world::Box& obstacle) {
    return room.low.x - kMinGap >= obstacle.low.x + obstacle.size.x ||
           obstacle.low.x >= room.low.x + room.size.x + kMinGap ||
           room.low.z - kMinGap >= obstacle.low.z + obstacle.size.z ||
           obstacle.low.z >= room.low.z + room.size.z + kMinGap;
}

std::optional<Room> make_room(const world::Land& land, const world::Box& area,
                              std::int32_t max_unevenness) {
    Room room{.area = area};
    bool first = true;
    for (std::int32_t x = 0; x < area.size.x + kSampleStep; x += kSampleStep) {
        for (std::int32_t z = 0; z < area.size.z + kSampleStep; z += kSampleStep) {
            const std::int32_t height =
                land::land_top(land, world::make_position({area.low.x + std::min(x, area.size.x), 0,
                                                           area.low.z + std::min(z, area.size.z)}));
            room.lowest = first ? height : std::min(room.lowest, height);
            room.highest = first ? height : std::max(room.highest, height);
            first = false;
            if (room.highest - room.lowest > max_unevenness) {
                return std::nullopt;
            }
        }
    }
    return room;
}

} // namespace

std::vector<Room> find_rooms(const world::Land& land, const RoomQuery& query,
                             const std::vector<world::Box>& occupied) {
    std::vector<Room> rooms;
    if (land.map == nullptr) {
        return rooms;
    }
    const auto align = [](std::int32_t at) { return world::divide_down(at, kAlign) * kAlign; };
    for (std::int32_t ring = 0; ring < kRings; ++ring) {
        const std::int32_t distance =
            query.min_distance +
            (((query.max_distance - query.min_distance) * ring) / (kRings - 1));
        for (std::int32_t index = 0; index < kRoomsPerRing; ++index) {
            const double angle = 2.0 * std::numbers::pi * index / kRoomsPerRing;
            const auto east = static_cast<std::int32_t>(std::lround(distance * std::cos(angle)));
            const auto south = static_cast<std::int32_t>(std::lround(distance * std::sin(angle)));
            const world::Box area = {
                .low =
                    {
                        align(query.from.x + east - (query.size.x / 2)),
                        0,
                        align(query.from.z + south - (query.size.z / 2)),
                    },
                .size = {query.size.x, 0, query.size.z},
            };
            if (!std::ranges::all_of(occupied,
                                     [&](const world::Box& box) { return is_clear(area, box); })) {
                continue;
            }
            if (const std::optional<Room> room = make_room(land, area, query.max_unevenness)) {
                rooms.push_back(*room);
            }
        }
    }
    // Puts equally level rooms in a random order that is the same on every
    // machine.
    const auto get_hash = [](const Room& room) {
        return chance::scrambled(
            (std::uint64_t{static_cast<std::uint32_t>(room.area.low.x)} << 32U) |
            static_cast<std::uint32_t>(room.area.low.z));
    };
    std::ranges::sort(rooms, [&get_hash](const Room& a, const Room& b) {
        const std::int32_t a_uneven = a.highest - a.lowest;
        const std::int32_t b_uneven = b.highest - b.lowest;
        return a_uneven != b_uneven ? a_uneven < b_uneven : get_hash(a) < get_hash(b);
    });
    return rooms;
}

} // namespace places
