#include "world/level.h"

#include <cmath>
#include <cstdint>

namespace world {

Position through(const Portal& portal, const Position& place) {
    return moved(portal.to, quarter_turned(from_to(portal.at, place), portal.turn));
}

Position back_through(const Portal& portal, const Position& place) {
    return moved(portal.at, quarter_turned(from_to(portal.to, place),
                                           static_cast<std::uint8_t>(4U - (portal.turn % 4U))));
}

bool goes_through(const Portal& portal, const Position& from, const Position& to) {
    const Vec3 a = from_to(portal.at, from);
    const Vec3 b = from_to(portal.at, to);
    const float half = kPortalWide * 0.5F;
    const auto point = [&](float share) {
        return Vec3{a.x + ((b.x - a.x) * share), a.y + ((b.y - a.y) * share),
                    a.z + ((b.z - a.z) * share)};
    };
    // Across the doorway from one side to the other, within it.
    const bool faces_east = portal.facing % 2U == 0;
    const float a_off = faces_east ? a.x : a.z;
    const float b_off = faces_east ? b.x : b.z;
    if ((a_off < 0.0F) == (b_off < 0.0F)) {
        return false;
    }
    const Vec3 in = point(a_off / (a_off - b_off));
    const float aside = faces_east ? in.z : in.x;
    return std::abs(aside) <= half && in.y >= 0.0F && in.y <= kPortalHigh;
}

Box portal_reach(const Portal& portal) {
    const Cell middle = cell_of(portal.at);
    return {.low = middle + Cell(-3, 0, -3), .size = {6, 7, 6}};
}

} // namespace world
