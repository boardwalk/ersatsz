#include "sim/moving_bodies.h"

#include "sim/convert.h"

#include "physics/layers.h"
#include "sim/shapes.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/StateRecorder.h>
#include <Jolt/Physics/StateRecorderImpl.h>

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace sim {

namespace {

// Hashes what Jolt would save, without saving it.
class HashingRecorder final : public JPH::StateRecorder {
public:
    explicit HashingRecorder(StateHasher& hasher) : hasher_(hasher) {}

    void WriteBytes(const void* data, std::size_t count) override {
        hasher_.add_bytes({static_cast<const char*>(data), count});
    }
    [[nodiscard]] bool IsFailed() const override {
        return false;
    }
    // Only written to.
    void ReadBytes(void* /*data*/, std::size_t /*count*/) override {}
    [[nodiscard]] bool IsEOF() const override {
        return true;
    }

private:
    StateHasher& hasher_;
};

} // namespace

const MovingBody& MovingBodies::get(ObjectId id) const {
    const auto at = std::ranges::lower_bound(bodies_, id, {}, &MovingBody::id);
    if (at == bodies_.end() || at->id != id) {
        throw std::out_of_range("the partition does not have this body");
    }
    return *at;
}

MovingBody& MovingBodies::get(ObjectId id) {
    return const_cast<MovingBody&>(std::as_const(*this).get(id)); // NOLINT
}

JPH::Body& MovingBodies::get_body(std::uint32_t index) const {
    return *physics_.GetBodyLockInterfaceNoLock().TryGetBody(physics::make_body_id(index));
}

std::uint32_t MovingBodies::find_free_index() const {
    std::uint32_t index = kFirstMoving;
    for (const std::uint32_t used : used_) {
        if (used != index) {
            break;
        }
        index += 1;
    }
    if (index >= kFirstCopy) {
        throw std::runtime_error("a partition has too many bodies");
    }
    return index;
}

void MovingBodies::create(std::uint32_t index, ObjectId id, const BodyDescription& description,
                          const BodyStart& start, bool is_active) {
    const bool is_dynamic = description.motion == Motion::Dynamic;
    JPH::BodyCreationSettings settings(
        make_shape(description.shape), convert_to_jolt(world::get_offset(origin_, start.position)),
        convert_to_jolt(start.orientation),
        is_dynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Kinematic,
        description.is_solid ? physics::kLayerMoving : physics::kLayerThrough);
    settings.mUserData = id.value;
    settings.mFriction = description.friction;
    settings.mRestitution = description.bounce;
    settings.mGravityFactor = description.gravity;
    settings.mLinearDamping = 0.0F;
    settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    settings.mMassPropertiesOverride.mMass = description.mass;
    if (is_dynamic) {
        // A fast one must not pass through something thin.
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
        if (description.locks_rotation) {
            settings.mAllowedDOFs = JPH::EAllowedDOFs::TranslationX |
                                    JPH::EAllowedDOFs::TranslationY |
                                    JPH::EAllowedDOFs::TranslationZ;
        }
    }
    // Rolls over the seams between the triangles and pieces of the ground.
    settings.mEnhancedInternalEdgeRemoval = true;
    settings.mLinearVelocity = convert_to_jolt(start.velocity);
    if (!description.locks_rotation) {
        settings.mAngularVelocity = convert_to_jolt(start.angular_velocity);
    }
    JPH::BodyInterface& bodies = physics_.GetBodyInterfaceNoLock();
    if (bodies.CreateBodyWithID(physics::make_body_id(index), settings) == nullptr) {
        throw std::runtime_error("the physics engine refuses a body");
    }
    bodies.AddBody(physics::make_body_id(index),
                   is_active ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
}

void MovingBodies::destroy(std::uint32_t index) {
    JPH::BodyInterface& bodies = physics_.GetBodyInterfaceNoLock();
    bodies.RemoveBody(physics::make_body_id(index));
    bodies.DestroyBody(physics::make_body_id(index));
}

MovingBody& MovingBodies::add(ObjectId id, const BodyDescription& description,
                              const BodyStart& start, std::optional<std::uint32_t> index) {
    const std::uint32_t chosen = index.value_or(find_free_index());
    create(chosen, id, description, start, true);
    used_.insert(chosen);
    MovingBody body;
    body.id = id;
    body.index = chosen;
    body.description = description;
    body.position = start.position;
    body.orientation = start.orientation;
    return *bodies_.insert(std::ranges::lower_bound(bodies_, id, {}, &MovingBody::id),
                           std::move(body));
}

void MovingBodies::set_description(MovingBody& body, const BodyDescription& description) {
    if (body.description == description) {
        return;
    }
    const BodyStart start = read(body);
    destroy(body.index);
    body.description = description;
    create(body.index, body.id, description, start, true);
}

void MovingBodies::remove(ObjectId id) {
    const auto at = std::ranges::lower_bound(bodies_, id, {}, &MovingBody::id);
    if (at != bodies_.end() && at->id == id) {
        destroy(at->index);
        used_.erase(at->index);
        bodies_.erase(at);
    }
}

void MovingBodies::clear() {
    for (const MovingBody& body : bodies_) {
        destroy(body.index);
    }
    bodies_.clear();
    used_.clear();
    clear_copies();
}

BodyStart MovingBodies::read(const MovingBody& body) const {
    const JPH::Body& found = get_body(body.index);
    return {
        .position =
            world::normalize(world::add_offset(origin_, convert_from_jolt(found.GetPosition()))),
        .orientation = convert_from_jolt(found.GetRotation()),
        .velocity = convert_from_jolt(found.GetLinearVelocity()),
        .angular_velocity = convert_from_jolt(found.GetAngularVelocity()),
    };
}

world::Vec3 MovingBodies::get_middle(const MovingBody& body) const {
    return convert_from_jolt(get_body(body.index).GetCenterOfMassPosition());
}

void MovingBodies::put(const MovingBody& body, const world::Position& position,
                       world::Orientation orientation) {
    physics_.GetBodyInterfaceNoLock().SetPositionAndRotation(
        physics::make_body_id(body.index), convert_to_jolt(world::get_offset(origin_, position)),
        convert_to_jolt(orientation), JPH::EActivation::Activate);
}

void MovingBodies::set_velocities(const MovingBody& body, world::Vec3 velocity,
                                  world::Vec3 angular_velocity) {
    physics_.GetBodyInterfaceNoLock().SetLinearAndAngularVelocity(
        physics::make_body_id(body.index), convert_to_jolt(velocity),
        body.description.locks_rotation ? JPH::Vec3::sZero() : convert_to_jolt(angular_velocity));
}

void MovingBodies::push(const MovingBody& body, world::Vec3 impulse,
                        const std::optional<world::Position>& at) {
    if (body.description.motion != Motion::Dynamic) {
        return;
    }
    JPH::BodyInterface& bodies = physics_.GetBodyInterfaceNoLock();
    const JPH::BodyID id = physics::make_body_id(body.index);
    if (at) {
        bodies.AddImpulse(id, convert_to_jolt(impulse),
                          convert_to_jolt(world::get_offset(origin_, *at)));
    } else {
        bodies.AddImpulse(id, convert_to_jolt(impulse));
    }
}

BodyCopy MovingBodies::copy(const MovingBody& body) const {
    return {
        .id = body.id,
        .description = body.description,
        .start = read(body),
        .is_active = get_body(body.index).IsActive(),
    };
}

Extent MovingBodies::measure(const MovingBody& body) const {
    const JPH::AABox& bounds = get_body(body.index).GetWorldSpaceBounds();
    return {
        .middle =
            world::normalize(world::add_offset(origin_, convert_from_jolt(bounds.GetCenter()))),
        .half = convert_from_jolt(bounds.GetExtent()),
    };
}

void MovingBodies::wake_around(const Extent& extent) {
    constexpr float kMargin = 0.1F; // metres
    JPH::AABox box = JPH::AABox::sFromTwoPoints(JPH::Vec3::sZero(), JPH::Vec3::sZero());
    box.ExpandBy(convert_to_jolt(extent.half) + JPH::Vec3::sReplicate(kMargin));
    box.Translate(convert_to_jolt(world::get_offset(origin_, extent.middle)));
    physics_.GetBodyInterfaceNoLock().ActivateBodiesInAABox(
        box, JPH::SpecifiedBroadPhaseLayerFilter(physics::kBroadPhaseMoving),
        JPH::SpecifiedObjectLayerFilter(physics::kLayerMoving));
}

void MovingBodies::set_copies(const std::vector<BodyCopy>& copies) {
    clear_copies();
    if (copies.size() > kMostBodies - kFirstCopy) {
        throw std::runtime_error("a partition has too many bodies beside it");
    }
    for (const BodyCopy& copy : copies) {
        create(kFirstCopy + copy_count_, copy.id, copy.description, copy.start, copy.is_active);
        copy_count_ += 1;
    }
}

void MovingBodies::update_copies(const std::vector<BodyCopy>& copies) {
    std::uint32_t index = kFirstCopy;
    for (const BodyCopy& copy : copies) {
        if (copy.is_active) {
            physics_.GetBodyInterfaceNoLock().SetLinearAndAngularVelocity(
                physics::make_body_id(index), convert_to_jolt(copy.start.velocity),
                copy.description.locks_rotation ? JPH::Vec3::sZero()
                                                : convert_to_jolt(copy.start.angular_velocity));
        }
        index += 1;
    }
}

void MovingBodies::clear_copies() {
    for (; copy_count_ > 0; --copy_count_) {
        destroy(kFirstCopy + copy_count_ - 1);
    }
}

record::Bytes MovingBodies::save(const MovingBody& body) const {
    JPH::StateRecorderImpl recorder;
    physics_.SaveBodyState(get_body(body.index), recorder);
    return {.bytes = recorder.GetData()};
}

bool MovingBodies::restore(const MovingBody& body, const record::Bytes& saved) {
    // Every body of the same sort has as much state.
    if (saved.bytes.size() != save(body).bytes.size()) {
        return false;
    }
    JPH::StateRecorderImpl recorder;
    recorder.WriteBytes(saved.bytes.data(), saved.bytes.size());
    physics_.RestoreBodyState(get_body(body.index), recorder);
    return !recorder.IsFailed();
}

void MovingBodies::add_to_hash(StateHasher& hasher, const MovingBody& body) const {
    HashingRecorder recorder(hasher);
    physics_.SaveBodyState(get_body(body.index), recorder);
}

} // namespace sim
