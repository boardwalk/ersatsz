#include "orientation_checks.h"

#include "common/check.h"
#include "record/fields.h"
#include "world/encoding.h"
#include "world/level.h"
#include "world/orientation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace {

using world::Orientation;
using world::Vec3;

bool is_near(Vec3 a, Vec3 b) {
    const Vec3 off = a - b;
    return std::hypot(off.x, off.y, off.z) < 1.0e-5F;
}

} // namespace

void check_orientations() {
    constexpr float kQuarter = 0.5F * std::numbers::pi_v<float>;
    const Vec3 up(0.0F, 1.0F, 0.0F);
    const Vec3 right(0.0F, 0.0F, 1.0F);
    check::expect(is_near(get_forward(world::make_orientation(kQuarter, 0, 0)), right * -1.0F) &&
                      is_near(get_forward(world::make_orientation(0, kQuarter, 0)), up) &&
                      is_near(rotate(world::make_orientation(0, 0, kQuarter), right), up * -1.0F),
                  "yaw turns left, pitch raises the front and roll lowers the right side");

    const Orientation all = world::make_orientation(0.7F, -0.4F, 1.1F);
    const Vec3 v(0.3F, -2.0F, 5.0F);
    check::expect(is_near(get_forward(all), {std::cos(-0.4F) * std::cos(0.7F), std::sin(-0.4F),
                                             -std::cos(-0.4F) * std::sin(0.7F)}) &&
                      is_near(rotate_back(all, rotate(all, v)), v) &&
                      is_near(rotate(rotate_around_up(all, 0.9F), v),
                              world::rotate_around_up(rotate(all, v), 0.9F)),
                  "an orientation turns vectors there and back, and through a portal");

    // Also almost west, where an angle from a cosine alone would be wrong, and straight up.
    const std::array ways = {
        Vec3(1.0F, 0.0F, 0.0F),    Vec3(-1.0F, 0.0F, 0.0F),  Vec3(-1.0F, 0.0F, 0.0003F),
        Vec3(1.0F, 0.0F, 0.0003F), Vec3(0.6F, 0.64F, 0.48F), Vec3(-0.48F, -0.64F, 0.6F),
        Vec3(0.0F, 1.0F, 0.0F),
    };
    check::expect(std::ranges::all_of(ways,
                                      [&](Vec3 way) {
                                          const Orientation along =
                                              world::make_orientation_along(way);
                                          return is_near(get_forward(along), way) &&
                                                 std::abs(rotate(along, right).y) < 1.0e-5F;
                                      }) &&
                      world::make_orientation_along({}) == Orientation(),
                  "an orientation along a way points there without a roll");

    Orientation read;
    check::expect(record::read_value(record::make_value(all), read) && read == all,
                  "an orientation is the same after it was saved");
}
