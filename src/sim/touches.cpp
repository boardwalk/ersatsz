#include "sim/touches.h"

#include "sim/convert.h"

#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>

#include <algorithm>
#include <tuple>
#include <utility>

namespace sim {

namespace {

float get_length(world::Vec3 v) {
    return convert_to_jolt(v).Length();
}

auto make_key(const TouchRecorder::Found& found) {
    const auto& [body, touch] = found;
    return std::tuple(body, touch.other, touch.offset.x, touch.offset.y, touch.offset.z,
                      touch.impulse.x, touch.impulse.y, touch.impulse.z);
}

// The offsets and velocities of the stronger touch count for more.
void merge(Touch& into, const Touch& more) {
    const float weight =
        get_length(more.impulse) / (get_length(into.impulse) + get_length(more.impulse));
    const auto mix = [weight](world::Vec3& a, world::Vec3 b) { a = a + ((b - a) * weight); };
    mix(into.offset, more.offset);
    mix(into.velocity, more.velocity);
    mix(into.own_velocity, more.own_velocity);
    into.impulse = into.impulse + more.impulse;
}

} // namespace

void TouchRecorder::add(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& where,
                        const JPH::ContactSettings& settings) {
    JPH::CollisionEstimationResult result;
    JPH::EstimateCollisionResponse(a, b, where, result, settings);
    float strength = 0.0F;
    JPH::Vec3 point = JPH::Vec3::sZero();
    for (JPH::uint i = 0; i < result.mContactImpulse.size(); ++i) {
        const float impulse = std::max(result.mContactImpulse[i], 0.0F);
        strength += impulse;
        point += impulse * where.GetWorldSpaceContactPointOn1(i);
    }
    // Close by, but they do not touch.
    if (!(strength > 0.0F)) {
        return;
    }
    point /= strength;
    const auto add_side = [&](const JPH::Body& self, const JPH::Body& other, JPH::Vec3 impulse) {
        if (self.IsStatic()) {
            return;
        }
        found_.push_back({
            .body = self.GetID().GetIndex(),
            .touch =
                {
                    .other = {other.GetUserData()},
                    .offset = convert_from_jolt(point - self.GetPosition()),
                    .impulse = convert_from_jolt(impulse),
                    .velocity = convert_from_jolt(other.GetPointVelocity(point)),
                    .own_velocity = convert_from_jolt(self.GetPointVelocity(point)),
                    .mass = other.IsDynamic() ? 1.0F / other.GetMotionProperties()->GetInverseMass()
                                              : 0.0F,
                },
        });
    };
    add_side(a, b, where.mWorldSpaceNormal * -strength);
    add_side(b, a, where.mWorldSpaceNormal * strength);
}

std::vector<TouchRecorder::Found> TouchRecorder::take() {
    std::vector<Found> found = std::exchange(found_, {});
    std::ranges::sort(found, {}, make_key);
    std::vector<Found> merged;
    for (const Found& each : found) {
        if (!merged.empty() && merged.back().body == each.body &&
            merged.back().touch.other == each.touch.other) {
            merge(merged.back().touch, each.touch);
        } else {
            merged.push_back(each);
        }
    }
    return merged;
}

} // namespace sim
