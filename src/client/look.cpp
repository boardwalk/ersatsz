#include "client/look.h"

#include "record/fields.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace client {

namespace {

constexpr float kSteps = 65536.0F / static_cast<float>(world::kSectorSize);

constexpr float kDirectionSteps = 10000.0F;

std::uint16_t convert_to_steps(float metres) {
    return static_cast<std::uint16_t>(std::clamp(std::floor(metres * kSteps), 0.0F, 65535.0F));
}

// The middle of the step, to halve the largest error.
float convert_to_metres(std::uint16_t steps) {
    return (static_cast<float>(steps) + 0.5F) / kSteps;
}

} // namespace

Spot make_spot(const world::Position& position) {
    // `position` may be measured from another sector.
    const world::Position within = world::add_offset(position, {});
    return {
        .sector = within.sector,
        .x = convert_to_steps(within.offset.x),
        .y = convert_to_steps(within.offset.y),
        .z = convert_to_steps(within.offset.z),
    };
}

world::Position get_position(const Spot& spot) {
    return {
        .sector = spot.sector,
        .offset = {convert_to_metres(spot.x), convert_to_metres(spot.y), convert_to_metres(spot.z)},
    };
}

Direction make_direction(world::Vec3 direction) {
    const auto convert = [](float value) {
        return static_cast<std::int16_t>(
            std::lround(std::clamp(value, -1.0F, 1.0F) * kDirectionSteps));
    };
    return {.x = convert(direction.x), .y = convert(direction.y), .z = convert(direction.z)};
}

world::Vec3 get_up(const Look& look) {
    return world::Vec3(static_cast<float>(look.up.x), static_cast<float>(look.up.y),
                       static_cast<float>(look.up.z)) *
           (1.0F / kDirectionSteps);
}

record::Value encode(const Look& look) {
    record::List list;
    const auto put = [&](std::int64_t whole) { list.items.push_back(record::make_value(whole)); };
    for (const Spot* spot : {&look.eye, &look.aim}) {
        put(spot->sector.x);
        put(spot->sector.y);
        put(spot->sector.z);
        put(spot->x);
        put(spot->y);
        put(spot->z);
    }
    put(look.up.x);
    put(look.up.y);
    put(look.up.z);
    put(look.extra_fov);
    put((look.behind_portal ? 1 : 0) + (look.jumped ? 2 : 0) + (look.map_open ? 4 : 0));
    return record::Value(std::move(list));
}

bool decode(const record::Value& value, Look& look) {
    constexpr std::size_t kNumbers = 17;
    const auto* list = value.get_if<record::List>();
    if (list == nullptr || list->items.size() != kNumbers) {
        return false;
    }
    std::size_t at = 0;
    bool good = true;
    const auto take = [&](auto& whole) {
        good = record::read_value(list->items[at++], whole) && good;
    };
    for (Spot* spot : {&look.eye, &look.aim}) {
        take(spot->sector.x);
        take(spot->sector.y);
        take(spot->sector.z);
        take(spot->x);
        take(spot->y);
        take(spot->z);
    }
    take(look.up.x);
    take(look.up.y);
    take(look.up.z);
    take(look.extra_fov);
    std::uint8_t flags = 0;
    take(flags);
    look.behind_portal = (flags & 1U) != 0;
    look.jumped = (flags & 2U) != 0;
    look.map_open = (flags & 4U) != 0;
    return good;
}

} // namespace client
