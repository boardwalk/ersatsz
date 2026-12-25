#include "world/level.h"

#include <cmath>
#include <cstdint>

namespace world {

Position get_exit_position(const Portal& portal, const Position& position) {
    return add_offset(portal.to,
                      rotate_quarters(get_offset(portal.position, position), portal.quarter_turns));
}

Position get_entry_position(const Portal& portal, const Position& position) {
    return add_offset(portal.position,
                      rotate_quarters(get_offset(portal.to, position),
                                      static_cast<std::uint8_t>(4U - (portal.quarter_turns % 4U))));
}

bool is_portal_crossed(const Portal& portal, const Position& from, const Position& to) {
    const Vec3 start = get_offset(portal.position, from);
    const Vec3 end = get_offset(portal.position, to);
    const float half_width = kPortalWidth * 0.5F;
    const auto point = [&](float share) {
        return Vec3{start.x + ((end.x - start.x) * share), start.y + ((end.y - start.y) * share),
                    start.z + ((end.z - start.z) * share)};
    };
    const bool faces_east = portal.facing % 2U == 0;
    const float start_distance = faces_east ? start.x : start.z;
    const float end_distance = faces_east ? end.x : end.z;
    if ((start_distance < 0.0F) == (end_distance < 0.0F)) {
        return false;
    }
    const Vec3 crossing = point(start_distance / (start_distance - end_distance));
    const float sideways = faces_east ? crossing.z : crossing.x;
    return std::abs(sideways) <= half_width && crossing.y >= 0.0F && crossing.y <= kPortalHeight;
}

LevelObject make_portal_object(const Portal& portal) {
    return {
        .kind = "portal",
        .position = portal.position,
        .values =
            {
                {"leads_to", portal.to},
                {"facing", rotate_quarters({1.0F, 0.0F, 0.0F}, portal.facing)},
                {"quarter_turns", static_cast<double>(portal.quarter_turns)},
            },
    };
}

} // namespace world
