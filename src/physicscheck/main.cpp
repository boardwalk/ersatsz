// Checks that Jolt can serve a simulation that is deterministic and can be
// rewound. It runs a small scene three ways and compares a hash of the whole
// state after every tick:
//
//   1. A reference run, stepped on several threads. Its hashes make the
//      checksum that `build.py check` compares with the recorded one, so every
//      machine and configuration has to agree on it.
//   2. A run on one thread that keeps going back eight ticks and replaying
//      them, as a client does when a late input arrives.
//   3. Snapshots loaded into brand new worlds and stepped on from there, as
//      when a game is loaded or a server sends a region.
//
// The scene is a room of static blocks, loose boxes and balls, and a character
// that walks and jumps among them. Bodies are created and destroyed while it
// runs, so rewinding has to undo and redo that too.
//
// How state is saved here is how the simulation will have to do it. Jolt's
// SaveState covers only what its step changes; it does not record which bodies
// exist. So we give every body its ID ourselves, keep a record from which the
// body can be created again, and a snapshot is those records plus Jolt's data.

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
#include <cinttypes>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t kTicks = 600;
constexpr std::uint32_t kRollbackTicks = 8;
// Going back after every tick would cost eight more ticks for each one.
constexpr std::uint32_t kRollbackEvery = 3;
constexpr std::uint32_t kNewWorldEvery = 75;
constexpr std::uint32_t kNewWorldTicks = 60;
constexpr int kThreads = 3;

constexpr int kRoomHalfSize = 12;
constexpr int kLooseBodies = 150;
constexpr float kTickSeconds = 1.0F / 60.0F;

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

enum class Kind : std::uint8_t { Block, LooseBox, LooseBall };

// What our own state holds about a body: enough to create it again.
struct BodyRecord {
    Kind kind = Kind::Block;
    float size = 0.0F; // half the side of a box, or the radius of a ball
    float x = 0.0F;    // where it was created
    float y = 0.0F;
    float z = 0.0F;
};

struct Snapshot {
    std::map<std::uint32_t, BodyRecord> bodies;
    std::uint32_t next_id = 0;
    std::uint64_t random = 0;
    std::string jolt; // SaveState of the physics system, then of the character
};

JPH::BodyID body_id(std::uint32_t id) {
    return JPH::BodyID(id, 1);
}

class World {
public:
    explicit World(int threads) {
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
        settings->mShape =
            JPH::RotatedTranslatedShapeSettings(JPH::Vec3(0.0F, 0.9F, 0.0F), JPH::Quat::sIdentity(),
                                                new JPH::CapsuleShape(0.5F, 0.4F))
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

struct Mismatches {
    std::uint64_t count = 0;
    std::uint32_t first_tick = 0;
};

void compare(Mismatches& mismatches, const World& world,
             const std::vector<std::uint64_t>& reference, std::uint32_t tick) {
    if (world.hash() != reference.at(tick)) {
        if (mismatches.count == 0) {
            mismatches.first_tick = tick;
        }
        mismatches.count += 1;
    }
}

bool report(const char* what, const Mismatches& mismatches) {
    if (mismatches.count == 0) {
        return true;
    }
    std::fprintf(stderr,
                 "ersatsz-physicscheck: %s disagreed with the reference run on %" PRIu64
                 " ticks, first on tick %" PRIu32 "\n",
                 what, mismatches.count, mismatches.first_tick);
    return false;
}

// Returns whether every run agreed. The checksum is of the reference run.
bool run(std::uint64_t& checksum) {
    // The reference run.
    std::vector<std::uint64_t> reference(kTicks + 1);
    std::vector<Snapshot> snapshots(kTicks + 1);
    {
        World world(kThreads);
        world.build();
        for (std::uint32_t tick = 0; tick <= kTicks; ++tick) {
            if (tick > 0) {
                world.step(tick);
            }
            reference.at(tick) = world.hash();
            snapshots.at(tick) = world.save();
        }
    }
    checksum = kFnvOffset;
    for (const std::uint64_t value : reference) {
        checksum = hash_bytes(checksum, value, 8);
    }

    // Going back and replaying, on one thread.
    Mismatches rollback;
    {
        World world(1);
        world.build();
        for (std::uint32_t tick = 1; tick <= kTicks; ++tick) {
            world.step(tick);
            compare(rollback, world, reference, tick);
            if (tick < kRollbackTicks || tick % kRollbackEvery != 0) {
                continue;
            }
            const std::uint32_t back_to = tick - kRollbackTicks;
            if (!world.restore(snapshots.at(back_to))) {
                std::fprintf(stderr, "ersatsz-physicscheck: Jolt refused a snapshot\n");
                return false;
            }
            compare(rollback, world, reference, back_to);
            for (std::uint32_t replay = back_to + 1; replay <= tick; ++replay) {
                world.step(replay);
                compare(rollback, world, reference, replay);
            }
        }
    }

    // Loading snapshots into new worlds.
    Mismatches new_world;
    for (std::uint32_t from = 0; from + kNewWorldTicks <= kTicks; from += kNewWorldEvery) {
        World world(kThreads);
        if (!world.restore(snapshots.at(from))) {
            std::fprintf(stderr, "ersatsz-physicscheck: Jolt refused a snapshot\n");
            return false;
        }
        compare(new_world, world, reference, from);
        for (std::uint32_t tick = from + 1; tick <= from + kNewWorldTicks; ++tick) {
            world.step(tick);
            compare(new_world, world, reference, tick);
        }
    }

    const bool rollback_agreed = report("going back and replaying", rollback);
    const bool new_world_agreed = report("a snapshot loaded into a new world", new_world);
    return rollback_agreed && new_world_agreed;
}

int check() {
    JPH::RegisterDefaultAllocator();
    JPH::Trace = trace;
#ifdef JPH_ENABLE_ASSERTS
    JPH::AssertFailed = assert_failed;
#endif
    JPH::Factory::sInstance = new JPH::Factory;
    JPH::RegisterTypes();

    std::uint64_t checksum = 0;
    const bool agreed = run(checksum);

    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;

    if (!agreed) {
        return 1;
    }
    std::printf("ersatsz-physicscheck: %" PRIu32 " ticks, checksum %016" PRIx64 "\n", kTicks,
                checksum);
    return 0;
}

} // namespace

int main() {
    try {
        return check();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-physicscheck: %s\n", error.what());
        return 1;
    }
}
