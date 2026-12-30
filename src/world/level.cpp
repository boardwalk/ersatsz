#include "world/level.h"

#include <Jolt/Jolt.h>

#include <Jolt/Math/Trigonometry.h>
#include <cmath>

namespace world {

namespace {

float get_length_along(Vec3 offset, Vec3 level_direction) {
    return (offset.x * level_direction.x) + (offset.z * level_direction.z);
}

} // namespace

Vec3 rotate_around_up(Vec3 v, float turn) {
    const float sin = JPH::Sin(turn);
    const float cos = JPH::Cos(turn);
    return {(v.x * cos) - (v.z * sin), v.y, (v.x * sin) + (v.z * cos)};
}

float get_distance_along_facing(const Portal& portal, const Position& position) {
    return get_length_along(get_offset(portal.position, position), portal.facing);
}

Position get_exit_position(const Portal& portal, const Position& position) {
    return add_offset(portal.to,
                      rotate_around_up(get_offset(portal.position, position), portal.turn));
}

Position get_entry_position(const Portal& portal, const Position& position) {
    return add_offset(portal.position,
                      rotate_around_up(get_offset(portal.to, position), -portal.turn));
}

std::optional<float> find_portal_crossing(const Portal& portal, const Position& from,
                                          const Position& to) {
    const Vec3 start = get_offset(portal.position, from);
    const Vec3 end = get_offset(portal.position, to);
    const float half_width = kPortalWidth * 0.5F;
    const auto point = [&](float share) {
        return Vec3{start.x + ((end.x - start.x) * share), start.y + ((end.y - start.y) * share),
                    start.z + ((end.z - start.z) * share)};
    };
    const float start_distance = get_length_along(start, portal.facing);
    const float end_distance = get_length_along(end, portal.facing);
    if ((start_distance < 0.0F) == (end_distance < 0.0F)) {
        return std::nullopt;
    }
    const float share = start_distance / (start_distance - end_distance);
    const Vec3 crossing = point(share);
    const float sideways = get_length_along(crossing, {-portal.facing.z, 0.0F, portal.facing.x});
    const bool is_inside =
        std::abs(sideways) <= half_width && crossing.y >= 0.0F && crossing.y <= kPortalHeight;
    return is_inside ? std::optional(share) : std::nullopt;
}

bool is_portal_crossed(const Portal& portal, const Position& from, const Position& to) {
    return find_portal_crossing(portal, from, to).has_value();
}

LevelObject make_portal_object(const Portal& portal) {
    return {
        .kind = "portal",
        .position = portal.position,
        .values =
            {
                {"leads_to", portal.to},
                {"turn", static_cast<double>(portal.turn)},
            },
        .orientation = make_orientation_along(portal.facing),
    };
}

} // namespace world
