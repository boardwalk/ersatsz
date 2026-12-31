#include "world/level.h"

#include <Jolt/Jolt.h>

#include <Jolt/Math/Trigonometry.h>
#include <cmath>

namespace world {

Vec3 rotate_around_up(Vec3 v, float turn) {
    const float sin = JPH::Sin(turn);
    const float cos = JPH::Cos(turn);
    return {(v.x * cos) - (v.z * sin), v.y, (v.x * sin) + (v.z * cos)};
}

Position get_portal_middle(const Portal& portal) {
    return add_offset(portal.position,
                      rotate(portal.orientation, {0.0F, kPortalHeight * 0.5F, 0.0F}));
}

float get_distance_through(const Portal& portal, const Position& position) {
    return rotate_back(portal.orientation, get_offset(portal.position, position)).x;
}

Position get_exit_position(const Portal& portal, const Position& position) {
    return add_offset(portal.to, rotate(portal.turn, get_offset(portal.position, position)));
}

Position get_entry_position(const Portal& portal, const Position& position) {
    return add_offset(portal.position, rotate_back(portal.turn, get_offset(portal.to, position)));
}

std::optional<float> find_portal_crossing(const Portal& portal, const Position& from,
                                          const Position& to) {
    const Vec3 start = rotate_back(portal.orientation, get_offset(portal.position, from));
    const Vec3 end = rotate_back(portal.orientation, get_offset(portal.position, to));
    if ((start.x < 0.0F) == (end.x < 0.0F)) {
        return std::nullopt;
    }
    const float share = start.x / (start.x - end.x);
    const Vec3 crossing = start + ((end - start) * share);
    const bool is_inside = std::abs(crossing.z) <= kPortalWidth * 0.5F && crossing.y >= 0.0F &&
                           crossing.y <= kPortalHeight;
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
                {"exit_orientation", portal.turn * portal.orientation},
                {"leads_to", portal.to},
            },
        .orientation = portal.orientation,
    };
}

} // namespace world
