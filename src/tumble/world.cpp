// See world.h.

#include "tumble/world.h"

// Jolt.h has to come before every other Jolt header.
// clang-format off
#include <Jolt/Jolt.h>
// clang-format on

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/IssueReporting.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/RegisterTypes.h>

#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace tumble {

namespace {

constexpr int kRoomHalfSize = 12;
constexpr int kLooseBodies = 150;

// Memory Jolt may use for scratch work within one step.
constexpr std::size_t kTempAllocatorBytes = std::size_t{16} << 20U;

constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

std::uint64_t hash_bytes(std::uint64_t hash, std::uint64_t value, unsigned byte_count) {
    for (unsigned i = 0; i < byte_count; ++i) {
        hash ^= (value >> (8U * i)) & 0xffU;
        hash *= kFnvPrime;
    }
    return hash;
}

// Jolt sorts bodies into layers to skip pairs that can never collide. Two are
// enough here: things that never move, and things that do.
constexpr JPH::ObjectLayer kLayerStill = 0;
constexpr JPH::ObjectLayer kLayerMoving = 1;
constexpr JPH::BroadPhaseLayer kBroadPhaseStill(0);
constexpr JPH::BroadPhaseLayer kBroadPhaseMoving(1);

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    [[nodiscard]] JPH::uint GetNumBroadPhaseLayers() const override {
        return 2;
    }
    [[nodiscard]] JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return layer == kLayerMoving ? kBroadPhaseMoving : kBroadPhaseStill;
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    [[nodiscard]] const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        return layer == kBroadPhaseMoving ? "moving" : "still";
    }
#endif
};

class LayerVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer a, JPH::BroadPhaseLayer b) const override {
        return a == kLayerMoving || b == kBroadPhaseMoving;
    }
};

class LayerVsLayer final : public JPH::ObjectLayerPairFilter {
public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        return a == kLayerMoving || b == kLayerMoving;
    }
};

JPH::BodyID body_id(std::uint32_t id) {
    return JPH::BodyID(id, 1);
}

// Jolt reports problems through a function of this shape.
// NOLINTNEXTLINE(modernize-avoid-variadic-functions)
void trace(const char* format, ...) {
    std::va_list arguments;
    va_start(arguments, format);
    std::vfprintf(stderr, format, arguments);
    va_end(arguments);
    std::fputc('\n', stderr);
}

#ifdef JPH_ENABLE_ASSERTS
bool assert_failed(const char* expression, const char* message, const char* file, JPH::uint line) {
    std::fprintf(stderr, "%s:%u: Jolt assertion failed: %s %s\n", file, line, expression,
                 message != nullptr ? message : "");
    return true; // stop here
}
#endif

} // namespace

class World::Scene {
public:
    explicit Scene(int threads) {
        if (threads > 1) {
            jobs_ = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs,
                                                               JPH::cMaxPhysicsBarriers, threads);
        } else {
            jobs_ = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
        }
        const JPH::uint max_bodies = 4096;
        const JPH::uint max_body_pairs = 16384;
        const JPH::uint max_contacts = 8192;
        physics_.Init(max_bodies, 0, max_body_pairs, max_contacts, broad_phase_layers_,
                      layer_vs_broad_phase_, layer_vs_layer_);

        // A capsule 1.8 m tall standing on its end.
        const JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings;
        settings->mShape = JPH::RotatedTranslatedShapeSettings(
                               JPH::Vec3(0.0F, kCharacterHalfHeight + kCharacterRadius, 0.0F),
                               JPH::Quat::sIdentity(),
                               new JPH::CapsuleShape(kCharacterHalfHeight, kCharacterRadius))
                               .Create()
                               .Get();
        character_ = new JPH::CharacterVirtual(settings, JPH::RVec3(0.0F, 2.0F, 0.0F),
                                               JPH::Quat::sIdentity(), &physics_);
    }

    // Fills an empty world with the scene.
    void build() {
        for (int x = -kRoomHalfSize; x < kRoomHalfSize; ++x) {
            for (int z = -kRoomHalfSize; z < kRoomHalfSize; ++z) {
                add_block(x, -1, z);
                const bool wall = x == -kRoomHalfSize || x == kRoomHalfSize - 1 ||
                                  z == -kRoomHalfSize || z == kRoomHalfSize - 1;
                const bool start = x >= -1 && x <= 0 && z >= -1 && z <= 0;
                const bool pillar = !wall && !start && draw() % 16 == 0;
                if (wall || pillar) {
                    add_block(x, 0, z);
                    add_block(x, 1, z);
                }
            }
        }
        for (int i = 0; i < kLooseBodies; ++i) {
            add_loose_body();
        }
        physics_.OptimizeBroadPhase();
    }

    // One tick. Everything it does follows from the state and the tick number.
    void step(std::uint32_t tick) {
        if (tick % 30 == 0) {
            add_loose_body();
        }
        if (tick % 45 == 0) {
            remove_oldest_loose_body();
        }
        move_character(tick);
        physics_.Update(kTickSeconds, 1, &temp_, jobs_.get());
    }

    [[nodiscard]] Snapshot save() const {
        Snapshot snapshot;
        snapshot.bodies = bodies_;
        snapshot.next_id = next_id_;
        snapshot.random = random_;
        JPH::StateRecorderImpl recorder;
        physics_.SaveState(recorder);
        character_->SaveState(recorder);
        snapshot.jolt = recorder.GetData();
        return snapshot;
    }

    // Makes this world equal to the snapshot, whatever it holds now.
    [[nodiscard]] bool restore(const Snapshot& snapshot) {
        std::vector<std::uint32_t> extra;
        for (const auto& [id, record] : bodies_) {
            if (!snapshot.bodies.contains(id)) {
                extra.push_back(id);
            }
        }
        for (const std::uint32_t id : extra) {
            remove_body(id);
        }
        for (const auto& [id, record] : snapshot.bodies) {
            if (!bodies_.contains(id)) {
                // Where a loose body is created does not matter: Jolt's data
                // says where it is. Putting it somewhere else proves that.
                BodyRecord elsewhere = record;
                if (record.kind != Kind::Block) {
                    elsewhere.y += 40.0F;
                }
                create_body(id, elsewhere);
                bodies_[id] = record;
            }
        }
        next_id_ = snapshot.next_id;
        random_ = snapshot.random;

        JPH::StateRecorderImpl recorder;
        recorder.WriteBytes(snapshot.jolt.data(), snapshot.jolt.size());
        if (!physics_.RestoreState(recorder)) {
            return false;
        }
        character_->RestoreState(recorder);
        return true;
    }

    // A hash of everything a snapshot holds.
    [[nodiscard]] std::uint64_t hash() const {
        const Snapshot snapshot = save();
        std::uint64_t hash = kFnvOffset;
        for (const char c : snapshot.jolt) {
            hash = hash_bytes(hash, static_cast<unsigned char>(c), 1);
        }
        for (const auto& [id, record] : snapshot.bodies) {
            hash = hash_bytes(hash, id, 4);
            hash = hash_bytes(hash, static_cast<std::uint8_t>(record.kind), 1);
        }
        hash = hash_bytes(hash, snapshot.next_id, 4);
        return hash_bytes(hash, snapshot.random, 8);
    }

    [[nodiscard]] std::vector<BodyView> views() const {
        const JPH::BodyInterface& interface = physics_.GetBodyInterface();
        std::vector<BodyView> views;
        views.reserve(bodies_.size());
        for (const auto& [id, record] : bodies_) {
            JPH::RVec3 position;
            JPH::Quat rotation;
            interface.GetPositionAndRotation(body_id(id), position, rotation);
            views.push_back({
                .kind = record.kind,
                .size = record.size,
                .position = {position.GetX(), position.GetY(), position.GetZ()},
                .rotation = {rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()},
            });
        }
        return views;
    }

    [[nodiscard]] std::array<float, 3> character_position() const {
        const JPH::RVec3 feet = character_->GetPosition();
        return {feet.GetX(), feet.GetY() + kCharacterHalfHeight + kCharacterRadius, feet.GetZ()};
    }

private:
    std::uint32_t draw() {
        random_ ^= random_ << 13U;
        random_ ^= random_ >> 7U;
        random_ ^= random_ << 17U;
        return static_cast<std::uint32_t>(random_ >> 32U);
    }

    // A number in [0, 1).
    float draw_unit() {
        return static_cast<float>(draw() >> 8U) / 16777216.0F;
    }

    void create_body(std::uint32_t id, const BodyRecord& record) {
        const bool still = record.kind == Kind::Block;
        JPH::RefConst<JPH::Shape> shape;
        if (record.kind == Kind::LooseBall) {
            shape = new JPH::SphereShape(record.size);
        } else {
            shape = new JPH::BoxShape(JPH::Vec3::sReplicate(record.size));
        }
        const JPH::BodyCreationSettings settings(
            shape, JPH::RVec3(record.x, record.y, record.z), JPH::Quat::sIdentity(),
            still ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic,
            still ? kLayerStill : kLayerMoving);
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        const JPH::Body* body = bodies.CreateBodyWithID(body_id(id), settings);
        JPH_ASSERT(body != nullptr);
        bodies.AddBody(body->GetID(),
                       still ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    }

    void add_body(const BodyRecord& record) {
        create_body(next_id_, record);
        bodies_[next_id_] = record;
        next_id_ += 1;
    }

    void remove_body(std::uint32_t id) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        bodies.RemoveBody(body_id(id));
        bodies.DestroyBody(body_id(id));
        bodies_.erase(id);
    }

    // A block fills one cell of a 1 m grid.
    void add_block(int x, int y, int z) {
        add_body({
            .kind = Kind::Block,
            .size = 0.5F,
            .x = static_cast<float>(x) + 0.5F,
            .y = static_cast<float>(y) + 0.5F,
            .z = static_cast<float>(z) + 0.5F,
        });
    }

    void add_loose_body() {
        const float reach = static_cast<float>(kRoomHalfSize) - 3.0F;
        const Kind kind = draw() % 2 == 0 ? Kind::LooseBox : Kind::LooseBall;
        const float size = 0.25F + (0.25F * draw_unit());
        const float x = reach * ((2.0F * draw_unit()) - 1.0F);
        const float y = 2.0F + (8.0F * draw_unit());
        const float z = reach * ((2.0F * draw_unit()) - 1.0F);
        add_body({
            .kind = kind,
            .size = size,
            .x = x,
            .y = y,
            .z = z,
        });
    }

    void remove_oldest_loose_body() {
        for (const auto& [id, record] : bodies_) {
            if (record.kind != Kind::Block) {
                remove_body(id);
                return;
            }
        }
    }

    // Walks in a direction that changes every 40 ticks, and jumps now and then.
    void move_character(std::uint32_t tick) {
        constexpr float kDiagonal = 0.70710677F;
        struct Direction {
            float x;
            float z;
        };
        constexpr std::array kDirections = {
            Direction{.x = 1.0F, .z = 0.0F},  Direction{.x = kDiagonal, .z = kDiagonal},
            Direction{.x = 0.0F, .z = 1.0F},  Direction{.x = -kDiagonal, .z = kDiagonal},
            Direction{.x = -1.0F, .z = 0.0F}, Direction{.x = -kDiagonal, .z = -kDiagonal},
            Direction{.x = 0.0F, .z = -1.0F}, Direction{.x = kDiagonal, .z = -kDiagonal},
        };
        constexpr float kWalkSpeed = 4.0F;
        constexpr float kJumpSpeed = 6.0F;
        const Direction& direction = kDirections.at((tick / 40) % kDirections.size());

        const JPH::Vec3 gravity = physics_.GetGravity();
        character_->UpdateGroundVelocity();
        const JPH::Vec3 ground = character_->GetGroundVelocity();
        const float rising = character_->GetLinearVelocity().GetY() - ground.GetY();
        const bool on_ground =
            character_->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;

        JPH::Vec3 velocity(0.0F, character_->GetLinearVelocity().GetY(), 0.0F);
        if (on_ground && rising < 0.1F) {
            velocity = ground;
            if (tick % 90 == 0) {
                velocity += JPH::Vec3(0.0F, kJumpSpeed, 0.0F);
            }
        }
        velocity += gravity * kTickSeconds;
        velocity += JPH::Vec3(direction.x * kWalkSpeed, 0.0F, direction.z * kWalkSpeed);
        character_->SetLinearVelocity(velocity);

        const JPH::CharacterVirtual::ExtendedUpdateSettings settings;
        character_->ExtendedUpdate(kTickSeconds, gravity, settings,
                                   physics_.GetDefaultBroadPhaseLayerFilter(kLayerMoving),
                                   physics_.GetDefaultLayerFilter(kLayerMoving), {}, {}, temp_);
    }

    BroadPhaseLayers broad_phase_layers_;
    LayerVsBroadPhase layer_vs_broad_phase_;
    LayerVsLayer layer_vs_layer_;
    JPH::PhysicsSystem physics_;
    JPH::TempAllocatorImpl temp_{kTempAllocatorBytes};
    std::unique_ptr<JPH::JobSystem> jobs_;
    JPH::Ref<JPH::CharacterVirtual> character_;

    std::map<std::uint32_t, BodyRecord> bodies_;
    std::uint32_t next_id_ = 0;
    std::uint64_t random_ = 88172645463325252ULL;
};

Runtime::Runtime() {
    JPH::RegisterDefaultAllocator();
    JPH::Trace = trace;
#ifdef JPH_ENABLE_ASSERTS
    JPH::AssertFailed = assert_failed;
#endif
    JPH::Factory::sInstance = new JPH::Factory;
    JPH::RegisterTypes();
}

Runtime::~Runtime() {
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
}

World::World(int threads) : scene_(std::make_unique<Scene>(threads)) {}
World::~World() = default;

void World::build() {
    scene_->build();
}

void World::step(std::uint32_t tick) {
    scene_->step(tick);
}

Snapshot World::save() const {
    return scene_->save();
}

bool World::restore(const Snapshot& snapshot) {
    return scene_->restore(snapshot);
}

std::uint64_t World::hash() const {
    return scene_->hash();
}

std::vector<BodyView> World::bodies() const {
    return scene_->views();
}

std::array<float, 3> World::character_position() const {
    return scene_->character_position();
}

} // namespace tumble
