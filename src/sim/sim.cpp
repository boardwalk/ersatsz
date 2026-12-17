// See sim.h.

#include "sim/sim.h"

#include "physics/layers.h"

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorderImpl.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sim {

namespace {

// Memory the physics engine may use for scratch work within one step.
constexpr std::size_t kTempAllocatorBytes = std::size_t{4} << 20U;

constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

std::uint64_t hash_bytes(std::uint64_t hash, std::uint64_t value, unsigned byte_count) {
    for (unsigned i = 0; i < byte_count; ++i) {
        hash ^= (value >> (8U * i)) & 0xffU;
        hash *= kFnvPrime;
    }
    return hash;
}

std::uint64_t hash_vec3(std::uint64_t hash, world::Vec3 value) {
    hash = hash_bytes(hash, std::bit_cast<std::uint32_t>(value.x), 4);
    hash = hash_bytes(hash, std::bit_cast<std::uint32_t>(value.y), 4);
    return hash_bytes(hash, std::bit_cast<std::uint32_t>(value.z), 4);
}

JPH::Vec3 to_jolt(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

world::Vec3 from_jolt(JPH::Vec3 value) {
    return {value.GetX(), value.GetY(), value.GetZ()};
}

// Speed along the ground, east and south.
struct Speed {
    float x = 0.0F;
    float z = 0.0F;
};

// `from`, changed by at most `most` towards `to`.
Speed approach(Speed from, Speed to, float most) {
    const float x = to.x - from.x;
    const float z = to.z - from.z;
    const float distance = std::sqrt((x * x) + (z * z));
    if (distance <= most) {
        return to;
    }
    return {.x = from.x + (x * (most / distance)), .z = from.z + (z * (most / distance))};
}

} // namespace

class Partition::State {
public:
    State(const std::vector<world::Piece>& pieces, const world::Position& spawn, Ground ground,
          std::vector<world::Portal> portals, std::vector<world::Lock> locks, Nearby nearby)
        : ground_(std::move(ground)), nearby_(std::move(nearby)), portals_(std::move(portals)),
          locks_(std::move(locks)),
          origin_(world::position_of(world::first_cell(world::normalized(spawn).sector))) {
        const JPH::uint max_bodies = 4096;
        const JPH::uint max_body_pairs = 4096;
        const JPH::uint max_contacts = 4096;
        physics_.Init(max_bodies, 0, max_body_pairs, max_contacts, broad_phase_layers_,
                      layer_vs_broad_phase_, layer_vs_layer_);
        add_ground(pieces);
        if (gathers()) {
            gather_ground(chunk_under(spawn));
        }
        shut_doors();

        const JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings;
        // A capsule standing on its end, with the feet at its own origin.
        settings->mShape = JPH::RotatedTranslatedShapeSettings(
                               JPH::Vec3(0.0F, kCharacterHalfHeight + kCharacterRadius, 0.0F),
                               JPH::Quat::sIdentity(),
                               new JPH::CapsuleShape(kCharacterHalfHeight, kCharacterRadius))
                               .Create()
                               .Get();
        // Only what touches the rounded bottom of the capsule holds it up.
        settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -kCharacterRadius);
        // Do not catch on the lines where two pieces of the ground meet.
        settings->mEnhancedInternalEdgeRemoval = true;
        const world::Vec3 feet = world::from_to(origin_, spawn);
        character_ =
            new JPH::CharacterVirtual(settings, to_jolt(feet), JPH::Quat::sIdentity(), &physics_);
        controller_.safe = feet;
    }

    void step(const Input& input) {
        // Where the character stands as the tick begins says where the tick
        // is measured from, and what ground there is for it.
        use_keys();
        const world::Position feet = world::moved(origin_, from_jolt(character_->GetPosition()));
        if (feet.sector != origin_.sector) {
            measure_from(feet.sector);
        }
        if (gathers() && chunk_under(feet) != ground_round_) {
            gather_ground(chunk_under(feet));
        }
        const world::Vec3 before = from_jolt(character_->GetPosition());
        move_character(input);
        physics_.Update(kTickSeconds, 1, &temp_, &jobs_);
        go_through_portals(before);
        tick_ += 1;
    }

    [[nodiscard]] std::uint64_t tick() const {
        return tick_;
    }

    [[nodiscard]] std::uint32_t falls() const {
        return controller_.falls;
    }

    [[nodiscard]] std::uint32_t portals() const {
        return controller_.portals;
    }

    [[nodiscard]] const std::vector<std::uint64_t>& keys() const {
        return controller_.keys;
    }

    [[nodiscard]] const std::vector<std::uint64_t>& doors() const {
        return controller_.doors;
    }

    [[nodiscard]] CharacterView character() const {
        const bool standing = on_ground();
        return {
            .feet = world::moved(origin_, from_jolt(character_->GetPosition())),
            .velocity = from_jolt(character_->GetLinearVelocity()),
            .facing = controller_.facing,
            .on_ground = standing,
            .ground_up = standing ? from_jolt(ground_normal()) : world::Vec3(0.0F, 1.0F, 0.0F),
        };
    }

    [[nodiscard]] std::optional<float> ground_below(const world::Position& from,
                                                    float reach) const {
        return ground_below(world::from_to(origin_, from), reach);
    }

    [[nodiscard]] Snapshot save() const {
        Snapshot snapshot;
        snapshot.tick = tick_;
        snapshot.controller = controller_;
        JPH::StateRecorderImpl recorder;
        physics_.SaveState(recorder);
        character_->SaveState(recorder);
        snapshot.physics = recorder.GetData();
        snapshot.origin = origin_.sector;
        snapshot.ground = ground_round_;
        return snapshot;
    }

    [[nodiscard]] bool restore(const Snapshot& snapshot) {
        // The physics engine's state is of the bodies there were, measured
        // from where they were, so the ground has to be what it was first.
        if (snapshot.origin != origin_.sector) {
            measure_from(snapshot.origin);
        }
        if (gathers() && snapshot.ground && snapshot.ground != ground_round_) {
            gather_ground(*snapshot.ground);
        }
        if (snapshot.controller.doors != controller_.doors) {
            controller_.doors = snapshot.controller.doors;
            shut_doors();
        }
        JPH::StateRecorderImpl recorder;
        recorder.WriteBytes(snapshot.physics.data(), snapshot.physics.size());
        if (!physics_.RestoreState(recorder)) {
            return false;
        }
        character_->RestoreState(recorder);
        tick_ = snapshot.tick;
        controller_ = snapshot.controller;
        return true;
    }

    [[nodiscard]] std::uint64_t hash() const {
        const Snapshot snapshot = save();
        const Controller& controller = snapshot.controller;
        std::uint64_t hash = kFnvOffset;
        hash = hash_bytes(hash, snapshot.tick, 8);
        hash = hash_bytes(hash, controller.buttons, 1);
        hash = hash_bytes(hash, controller.late_jump, 1);
        hash = hash_bytes(hash, controller.early_jump, 1);
        hash = hash_bytes(hash, controller.jumping ? 1 : 0, 1);
        hash = hash_bytes(hash, controller.grounded, 2);
        hash = hash_bytes(hash, controller.falls, 4);
        hash = hash_bytes(hash, controller.portals, 4);
        for (const std::vector<std::uint64_t>* ids : {&controller.keys, &controller.doors}) {
            hash = hash_bytes(hash, ids->size(), 4);
            for (const std::uint64_t id : *ids) {
                hash = hash_bytes(hash, id, 8);
            }
        }
        hash = hash_vec3(hash, controller.facing);
        hash = hash_vec3(hash, controller.safe);
        for (const char c : snapshot.physics) {
            hash = hash_bytes(hash, static_cast<unsigned char>(c), 1);
        }
        if (snapshot.ground) {
            // Counted from the origin, like everything else.
            const world::Cell round = *snapshot.ground - world::first_cell(snapshot.origin);
            hash = hash_bytes(hash, static_cast<std::uint32_t>(round.x), 4);
            hash = hash_bytes(hash, static_cast<std::uint32_t>(round.z), 4);
        }
        return hash;
    }

private:
    // A cell's lowest corner, measured from the origin. Exact.
    [[nodiscard]] world::Vec3 corner(world::Cell cell) const {
        return world::from_to(origin_, world::position_of(cell));
    }

    // The same, for a point measured from the origin.
    [[nodiscard]] std::optional<float> ground_below(world::Vec3 from, float reach) const {
        const JPH::RRayCast ray(to_jolt(from), JPH::Vec3(0.0F, -reach, 0.0F));
        JPH::RayCastResult hit;
        if (!physics_.GetNarrowPhaseQuery().CastRay(ray, hit)) {
            return std::nullopt;
        }
        return hit.mFraction * reach;
    }

    // What a piece collides as, with where the piece is at `at`, measured
    // from the origin of the shapes. A piece that is turned is the solid its
    // corners enclose once they are turned, which is what is drawn of it.
    static void add_shape(JPH::StaticCompoundShapeSettings& shapes, const world::Piece& piece,
                          world::Vec3 at) {
        if (piece.shape == world::Shape::Box && piece.turn == world::Turn{}) {
            const JPH::Vec3 half = to_jolt(piece.size * 0.5F);
            shapes.AddShape(to_jolt(at) + half, JPH::Quat::sIdentity(), new JPH::BoxShape(half));
            return;
        }
        JPH::Array<JPH::Vec3> points;
        for (const world::Vec3 point : world::corners(piece)) {
            points.push_back(to_jolt(world::placed(piece, point)));
        }
        const JPH::ShapeSettings::ShapeResult hull = JPH::ConvexHullShapeSettings(points).Create();
        if (hull.HasError()) {
            throw std::runtime_error("a piece has no solid shape: " +
                                     std::string(std::string_view(hull.GetError())));
        }
        shapes.AddShape(to_jolt(at), JPH::Quat::sIdentity(), hull.Get());
    }

    // One still body for each chunk, made of the shapes of the chunk's pieces.
    // The same pieces always give the same bodies with the same IDs.
    void add_ground(const std::vector<world::Piece>& pieces) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        std::int32_t lowest = std::numeric_limits<std::int32_t>::max();
        std::uint32_t id = 0;
        for (const auto& [chunk, chunk_pieces] : world::by_chunk(pieces)) {
            JPH::StaticCompoundShapeSettings shapes;
            shapes.SetEmbedded();
            for (const world::Piece& piece : chunk_pieces) {
                add_shape(shapes, piece, world::from_to(world::position_of(chunk), piece.at));
                lowest = std::min(lowest, world::cell_of(world::bounds(piece).low).y);
            }
            const JPH::BodyCreationSettings settings(
                shapes.Create().Get(), to_jolt(corner(chunk)), JPH::Quat::sIdentity(),
                JPH::EMotionType::Static, physics::kLayerStill);
            const JPH::Body* body = bodies.CreateBodyWithID(physics::body_id(id), settings);
            JPH_ASSERT(body != nullptr);
            bodies.AddBody(body->GetID(), JPH::EActivation::DontActivate);
            still_.push_back({.body = body->GetID(), .chunk = chunk});
            id += 1;
        }
        lowest_still_ = lowest;
        // The doors come after the ground that may be made round the
        // character, until anything placed is gathered.
        constexpr std::uint32_t kMadeBodies = ((2 * kGroundChunks) + 1) * ((2 * kGroundChunks) + 1);
        first_door_ = id + kMadeBodies;
        settle_ground();
    }

    // What has to be done after any of the ground has changed or moved.
    void settle_ground() {
        physics_.OptimizeBroadPhase();
        const std::int32_t lowest = std::min(lowest_still_, lowest_made_);
        if (lowest != std::numeric_limits<std::int32_t>::max()) {
            fall_ends_ = corner({0, lowest, 0}).y - kFallDepth;
        }
    }

    // Measures everything from the lowest corner of another sector: the
    // ground, the character, and what the controller remembers. Whole
    // sectors are taken off or put on, which leaves a position near the new
    // origin as exact as a float can hold it.
    void measure_from(world::Sector sector) {
        const world::Position to = world::position_of(world::first_cell(sector));
        const world::Vec3 shift = world::from_to(to, origin_);
        origin_ = to;
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        for (const Still& still : still_) {
            bodies.SetPosition(still.body, to_jolt(corner(still.chunk)),
                               JPH::EActivation::DontActivate);
        }
        if (character_ != nullptr) {
            character_->SetPosition(character_->GetPosition() + to_jolt(shift));
        }
        controller_.safe = controller_.safe + shift;
        if (gathers() && ground_round_) {
            gather_ground(*ground_round_);
        } else {
            settle_ground();
        }
        shut_doors();
    }

    // Whether anything is gathered round the character as it goes.
    [[nodiscard]] bool gathers() const {
        return ground_ || nearby_;
    }

    // The chunk whose square of the grid a position is over, with nothing
    // for its height.
    [[nodiscard]] static world::Cell chunk_under(const world::Position& position) {
        const world::Cell chunk = world::chunk_of(world::cell_of(position));
        return {chunk.x, 0, chunk.z};
    }

    // The ground of one chunk, as one shape, and the cell it is measured
    // from: the chunk's corner, as low as its lowest piece.
    struct MadeGround {
        JPH::Ref<JPH::Shape> shape;
        world::Cell from;
    };

    [[nodiscard]] MadeGround make_ground(world::Cell chunk) const {
        const ChunkGround ground = ground_(chunk);
        const bool surface = !ground.faces.triangles.empty();
        if (ground.pieces.empty() && !surface) {
            return {.shape = nullptr, .from = chunk};
        }
        world::Cell from(chunk.x, std::numeric_limits<std::int32_t>::max(), chunk.z);
        for (const world::Piece& piece : ground.pieces) {
            from.y = std::min(from.y, world::cell_of(world::bounds(piece).low).y);
        }
        if (surface) {
            from.y = std::min(from.y, ground.faces.from.y);
        }
        JPH::StaticCompoundShapeSettings shapes;
        shapes.SetEmbedded();
        for (const world::Piece& piece : ground.pieces) {
            add_shape(shapes, piece, world::from_to(world::position_of(from), piece.at));
        }
        if (surface) {
            add_surface(
                shapes, ground.faces,
                world::from_to(world::position_of(from), world::position_of(ground.faces.from)));
        }
        return {.shape = shapes.Create().Get(), .from = from};
    }

    // A surface of triangles as one shape that is bumped into from either
    // side, with where it is measured from at `at`.
    static void add_surface(JPH::StaticCompoundShapeSettings& shapes, const world::LandFaces& faces,
                            world::Vec3 at) {
        JPH::TriangleList triangles;
        triangles.reserve(faces.triangles.size());
        for (const std::array<world::Vec3, 3>& triangle : faces.triangles) {
            triangles.emplace_back(to_jolt(triangle[0]), to_jolt(triangle[1]),
                                   to_jolt(triangle[2]));
        }
        const JPH::ShapeSettings::ShapeResult mesh = JPH::MeshShapeSettings(triangles).Create();
        if (mesh.HasError()) {
            throw std::runtime_error("a surface of ground cannot be stood on: " +
                                     std::string(std::string_view(mesh.GetError())));
        }
        shapes.AddShape(to_jolt(at), JPH::Quat::sIdentity(), mesh.Get());
    }

    // The pieces of a group that has been placed, as one shape, and the
    // cell it is measured from: the corner of the chunk its first piece is
    // in, as low as its lowest piece.
    [[nodiscard]] static MadeGround make_group(const std::vector<world::Piece>& pieces) {
        if (pieces.empty()) {
            return {.shape = nullptr, .from = {}};
        }
        world::Cell from = world::chunk_of(world::cell_of(pieces.front().at));
        for (const world::Piece& piece : pieces) {
            from.y = std::min(from.y, world::cell_of(world::bounds(piece).low).y);
        }
        JPH::StaticCompoundShapeSettings shapes;
        shapes.SetEmbedded();
        for (const world::Piece& piece : pieces) {
            add_shape(shapes, piece, world::from_to(world::position_of(from), piece.at));
        }
        return {.shape = shapes.Create().Get(), .from = from};
    }

    // Adds a still body of a shape made as wanted, with the next ID.
    void add_made(const MadeGround& ground, std::uint32_t& id) {
        if (ground.shape != nullptr) {
            JPH::BodyInterface& bodies = physics_.GetBodyInterface();
            const JPH::BodyCreationSettings settings(
                ground.shape, to_jolt(corner(ground.from)), JPH::Quat::sIdentity(),
                JPH::EMotionType::Static, physics::kLayerStill);
            const JPH::Body* body = bodies.CreateBodyWithID(physics::body_id(id), settings);
            JPH_ASSERT(body != nullptr);
            bodies.AddBody(body->GetID(), JPH::EActivation::DontActivate);
            made_bodies_.push_back(body->GetID());
        }
        id += 1;
    }

    // Makes the ground that is made as wanted be that of the chunks round
    // one chunk, and no other; and what has been placed, likewise, over the
    // same square. Every body of it is taken away and put back, in the same
    // order and with the same IDs whatever was there before, so that the
    // physics engine is left the same however it got here. The doors come
    // after it, and are put back too.
    void gather_ground(world::Cell round) {
        // The doors' bodies come after those gathered, so they go first.
        remove_bodies(door_bodies_);
        remove_bodies(made_bodies_);
        std::int32_t lowest = std::numeric_limits<std::int32_t>::max();
        auto id = static_cast<std::uint32_t>(still_.size());
        std::map<world::Cell, MadeGround> kept;
        for (std::int32_t south = -kGroundChunks; south <= kGroundChunks; ++south) {
            for (std::int32_t east = -kGroundChunks; east <= kGroundChunks; ++east) {
                const world::Cell chunk =
                    round + world::Cell(east * world::kChunkCells, 0, south * world::kChunkCells);
                const auto made = made_.find(chunk);
                MadeGround ground{.shape = nullptr, .from = chunk};
                if (ground_) {
                    ground = made == made_.end() ? make_ground(chunk) : made->second;
                    kept.emplace(chunk, ground);
                }
                if (ground.shape != nullptr) {
                    lowest = std::min(lowest, ground.from.y);
                }
                add_made(ground, id);
            }
        }
        made_ = std::move(kept);
        placed_portals_.clear();
        placed_locks_.clear();
        if (nearby_) {
            const world::Cell reach(kGroundChunks * world::kChunkCells, 0,
                                    kGroundChunks * world::kChunkCells);
            const world::Cell chunk(world::kChunkCells, 0, world::kChunkCells);
            Placed placed = nearby_(round - reach, round + reach + chunk);
            std::map<std::uint64_t, MadeGround> kept_groups;
            for (const Placed::Group& group : placed.groups) {
                const auto made = groups_.find(group.id);
                const MadeGround& ground =
                    kept_groups
                        .emplace(group.id,
                                 made == groups_.end() ? make_group(group.pieces) : made->second)
                        .first->second;
                if (ground.shape != nullptr) {
                    lowest = std::min(lowest, ground.from.y);
                }
                add_made(ground, id);
            }
            groups_ = std::move(kept_groups);
            placed_portals_ = std::move(placed.portals);
            placed_locks_ = std::move(placed.locks);
        }
        first_door_ = id;
        ground_round_ = round;
        lowest_made_ = lowest;
        settle_ground();
        shut_doors();
    }

    // Every lock there is here: those given at the start, then those placed.
    template <typename Each> void each_lock(const Each& each) const {
        for (const world::Lock& lock : locks_) {
            each(lock);
        }
        for (const world::Lock& lock : placed_locks_) {
            each(lock);
        }
    }

    // Puts an id among others, lowest first, if it is not there.
    static void add_id(std::vector<std::uint64_t>& ids, std::uint64_t id) {
        const auto at = std::ranges::lower_bound(ids, id);
        if (at == ids.end() || *at != id) {
            ids.insert(at, id);
        }
    }

    [[nodiscard]] static bool has_id(const std::vector<std::uint64_t>& ids, std::uint64_t id) {
        return std::ranges::binary_search(ids, id);
    }

public:
    void carry(std::vector<std::uint64_t> keys, std::vector<std::uint64_t> doors) {
        std::ranges::sort(keys);
        std::ranges::sort(doors);
        controller_.keys = std::move(keys);
        controller_.doors = std::move(doors);
        shut_doors();
    }

    [[nodiscard]] bool holds(std::uint64_t lock) const {
        return has_id(controller_.keys, lock);
    }

    [[nodiscard]] bool opened(std::uint64_t lock) const {
        return has_id(controller_.doors, lock);
    }

private:
    // Standing on something. The physics engine does not count ground that the
    // character is moving away from, so this is false from the tick of a jump.
    [[nodiscard]] bool on_ground() const {
        return character_->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    }

    // The speed along the ground to have this tick: nearer to the speed asked
    // for, quickly on the ground and less quickly in the air.
    Speed run(const Input& input, bool grounded) {
        float ask_x = static_cast<float>(input.move_x) / 127.0F;
        float ask_z = static_cast<float>(input.move_z) / 127.0F;
        const float ask = std::sqrt((ask_x * ask_x) + (ask_z * ask_z));
        const bool asking = ask > 0.05F;
        if (asking) {
            controller_.facing = {ask_x / ask, 0.0F, ask_z / ask};
        }
        if (ask > 1.0F) {
            ask_x /= ask;
            ask_z /= ask;
        }
        float change = grounded ? kGroundBrake : kAirBrake;
        if (asking) {
            change = grounded ? kGroundPickUp : kAirPickUp;
        }
        const JPH::Vec3 velocity = character_->GetLinearVelocity();
        return approach({.x = velocity.GetX(), .z = velocity.GetZ()},
                        {.x = ask_x * kRunSpeed, .z = ask_z * kRunSpeed}, change * kTickSeconds);
    }

    // Whether a jump starts this tick. A press counts for a few ticks before
    // landing, and the ground for a few ticks after leaving it.
    bool jump_starts(const Input& input, bool grounded) {
        Controller& c = controller_;
        if (grounded) {
            c.grounded = static_cast<std::uint16_t>(std::min(c.grounded + 1, 60000));
            c.late_jump = kLateJumpTicks;
        } else {
            c.grounded = 0;
            c.late_jump = static_cast<std::uint8_t>(std::max(c.late_jump - 1, 0));
        }
        const bool pressed = (input.buttons & kJump) != 0 && (c.buttons & kJump) == 0;
        if (pressed) {
            c.early_jump = kEarlyJumpTicks;
        } else {
            c.early_jump = static_cast<std::uint8_t>(std::max(c.early_jump - 1, 0));
        }
        c.buttons = input.buttons;
        if (c.early_jump == 0 || c.late_jump == 0) {
            return false;
        }
        c.early_jump = 0;
        c.late_jump = 0;
        c.grounded = 0;
        c.jumping = true;
        return true;
    }

    // The way up from the ground the character walks on. The physics engine
    // also counts the character as on the ground when it is wedged against
    // something too steep to stand on that it cannot slide down, such as a
    // wall it runs into with the ground a little way below. The ground's
    // way up is then the wall's, straight across, or several walls'
    // averaged, which can be no way at all. Walking there is walking on
    // level ground.
    [[nodiscard]] JPH::Vec3 ground_normal() const {
        const JPH::Vec3 normal = character_->GetGroundNormal();
        // So written that a way up that is not a number is too steep.
        if (normal.GetY() >= character_->GetCosMaxSlopeAngle()) {
            return normal;
        }
        return JPH::Vec3::sAxisY();
    }

    // The speed to walk at: along the slope of the ground, so that a ramp is
    // run at the same speed as the flat. Ground that can be stood on is never
    // near upright, so its way up always points well up.
    [[nodiscard]] JPH::Vec3 along_ground(Speed along) const {
        const JPH::Vec3 normal = ground_normal();
        const float slope =
            -((normal.GetX() * along.x) + (normal.GetZ() * along.z)) / normal.GetY();
        return {along.x, slope, along.z};
    }

    // The speed to go up or down at when not walking. Only a jump goes up:
    // running off the top of a ramp does not launch the character.
    float rise_in_air(bool jump, bool stepped_off) {
        Controller& c = controller_;
        float rise = character_->GetLinearVelocity().GetY();
        if (jump) {
            rise = kJumpSpeed;
        } else if (c.jumping && (c.buttons & kJump) == 0) {
            rise = std::min(rise, kShortHopSpeed);
            c.jumping = false;
        } else if (stepped_off) {
            rise = std::min(rise, 0.0F);
        }
        if (rise <= 0.0F) {
            c.jumping = false;
        }
        const float gravity = rise > 0.0F ? kRiseGravity : kFallGravity;
        return std::max(rise - (gravity * kTickSeconds), -kFallSpeedLimit);
    }

    // Takes bodies out of the world for good.
    void remove_bodies(std::vector<JPH::BodyID>& ids) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        for (const JPH::BodyID body : ids) {
            bodies.RemoveBody(body);
            bodies.DestroyBody(body);
        }
        ids.clear();
    }

    // Makes the doors that are shut be there, and no others. Every door's
    // body is taken away and those that are shut are put back, in the same
    // order and with the same IDs whatever was there before, as the made
    // ground is, so that the physics engine is left the same however it got
    // here. The IDs come after those the ground and what is placed have.
    void shut_doors() {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        remove_bodies(door_bodies_);
        std::uint32_t id = first_door_;
        each_lock([&](const world::Lock& lock) {
            const std::uint32_t body_id = id++;
            if (opened(lock.id)) {
                return;
            }
            const world::Box& door = lock.door;
            const JPH::Vec3 half = to_jolt(world::to_metres(door.size) * 0.5F);
            const JPH::BodyCreationSettings settings(
                new JPH::BoxShape(half), to_jolt(corner(door.low)) + half, JPH::Quat::sIdentity(),
                JPH::EMotionType::Static, physics::kLayerStill);
            const JPH::Body* body = bodies.CreateBodyWithID(physics::body_id(body_id), settings);
            JPH_ASSERT(body != nullptr);
            bodies.AddBody(body->GetID(), JPH::EActivation::DontActivate);
            door_bodies_.push_back(body->GetID());
        });
        if (!locks_.empty() || !placed_locks_.empty()) {
            physics_.OptimizeBroadPhase();
        }
    }

    // Picks up any key the character has come to, and opens any door it has
    // come up to whose key it holds.
    void use_keys() {
        if (locks_.empty() && placed_locks_.empty()) {
            return;
        }
        const world::Position feet = world::moved(origin_, from_jolt(character_->GetPosition()));
        Controller& c = controller_;
        bool any = false;
        each_lock([&](const world::Lock& lock) {
            const world::Vec3 to_key = world::from_to(lock.key, feet);
            if (!holds(lock.id) && std::abs(to_key.x) < kKeyReach &&
                std::abs(to_key.z) < kKeyReach && to_key.y > -1.0F && to_key.y < 1.5F) {
                add_id(c.keys, lock.id);
            }
            if (!holds(lock.id) || opened(lock.id)) {
                return;
            }
            const world::Vec3 in = world::from_to(world::position_of(lock.door.low), feet);
            const world::Vec3 size = world::to_metres(lock.door.size);
            if (in.x > -kDoorReach && in.x < size.x + kDoorReach && in.z > -kDoorReach &&
                in.z < size.z + kDoorReach && in.y > -1.0F && in.y < size.y) {
                add_id(c.doors, lock.id);
                any = true;
            }
        });
        if (any) {
            shut_doors();
        }
    }

    // Puts the character where a portal leads, if its middle went through
    // the doorway of one on the way from where its feet were, `before`, to
    // where they are: as far from where it leads as it was from the doorway,
    // going on as it was, and turned as the portal turns. Measured from the
    // sector it comes out in from then on.
    void go_through_portals(world::Vec3 before) {
        if (portals_.empty() && placed_portals_.empty()) {
            return;
        }
        const world::Vec3 lift(0.0F, kCharacterHalfHeight + kCharacterRadius, 0.0F);
        const world::Position feet = world::moved(origin_, from_jolt(character_->GetPosition()));
        const world::Position from = world::moved(origin_, before + lift);
        const world::Position to = world::moved(feet, lift);
        // A copy: measuring from somewhere else gathers what is placed again.
        std::optional<world::Portal> gone;
        for (const std::vector<world::Portal>* each : {&portals_, &placed_portals_}) {
            for (const world::Portal& portal : *each) {
                if (!gone && world::goes_through(portal, from, to)) {
                    gone = portal;
                }
            }
        }
        if (!gone) {
            return;
        }
        const world::Position out = world::through(*gone, feet);
        const world::Vec3 velocity =
            world::quarter_turned(from_jolt(character_->GetLinearVelocity()), gone->turn);
        if (out.sector != origin_.sector) {
            measure_from(out.sector);
        }
        const world::Vec3 at = world::from_to(origin_, out);
        character_->SetPosition(to_jolt(at));
        character_->SetLinearVelocity(to_jolt(velocity));
        Controller& c = controller_;
        c.facing = world::quarter_turned(c.facing, gone->turn);
        c.portals += 1;
        c.safe = at;
    }

    // After a fall out of the world, goes back to where it was last safe to
    // stand. Otherwise remembers this spot if it is one: stood on for a
    // while, with ground under the middle of the feet.
    void recover_or_remember(world::Vec3 feet) {
        Controller& c = controller_;
        if (feet.y < fall_ends_) {
            character_->SetPosition(to_jolt(c.safe));
            character_->SetLinearVelocity(JPH::Vec3::sZero());
            c.falls += 1;
            c.grounded = 0;
            c.late_jump = 0;
            c.early_jump = 0;
            c.jumping = false;
        } else if (c.grounded >= kSafeTicks &&
                   ground_below(feet + world::Vec3(0.0F, 0.25F, 0.0F), 0.75F)) {
            c.safe = feet;
        }
    }

    void move_character(const Input& input) {
        const bool grounded = on_ground();
        // Off the ground since the last tick, and not by jumping.
        const bool stepped_off = !grounded && controller_.grounded > 0;
        const Speed along = run(input, grounded);
        const bool jump = jump_starts(input, grounded);
        const bool walking = grounded && !jump;

        // The speed to keep, and the speed to move at this tick. Walking, the
        // character is also pressed straight into the ground, which holds it
        // there without sliding it down a slope.
        JPH::Vec3 keep;
        JPH::Vec3 move;
        if (walking) {
            keep = along_ground(along);
            move = keep - (ground_normal() * (kFallGravity * kTickSeconds));
            controller_.jumping = false;
        } else {
            keep = JPH::Vec3(along.x, rise_in_air(jump, stepped_off), along.z);
            move = keep;
        }

        const float before = character_->GetPosition().GetY();
        const JPH::DefaultBroadPhaseLayerFilter broad_phase =
            physics_.GetDefaultBroadPhaseLayerFilter(physics::kLayerMoving);
        const JPH::DefaultObjectLayerFilter layers =
            physics_.GetDefaultLayerFilter(physics::kLayerMoving);
        const float gravity = keep.GetY() > 0.0F ? kRiseGravity : kFallGravity;
        character_->SetLinearVelocity(move);
        JPH::CharacterVirtual::ExtendedUpdateSettings settings;
        settings.mStickToFloorStepDown = JPH::Vec3::sZero(); // done below instead
        settings.mWalkStairsStepUp = JPH::Vec3(0.0F, kStepUp, 0.0F);
        character_->ExtendedUpdate(kTickSeconds, JPH::Vec3(0.0F, -gravity, 0.0F), settings,
                                   broad_phase, layers, {}, {}, temp_);
        // Running on to a ramp that leads down, the ground falls away under
        // the character. Put it back on ground that is only a little lower,
        // so that it runs down the ramp instead of dropping on to it. The
        // physics engine's own version of this gives up if the character was
        // nudged up at all on the way, which a join between two pieces can do.
        if (walking && !on_ground()) {
            character_->StickToFloor(JPH::Vec3(0.0F, -kStickDown, 0.0F), broad_phase, layers, {},
                                     {}, temp_);
        }
        // The physics engine moves the character but leaves the speed as it
        // was set. If something overhead stopped a jump, stop rising.
        const world::Vec3 feet = from_jolt(character_->GetPosition());
        if (!walking && keep.GetY() > 1.0F &&
            feet.y - before < 0.25F * keep.GetY() * kTickSeconds) {
            keep.SetY(0.0F);
            controller_.jumping = false;
        }
        character_->SetLinearVelocity(keep);
        recover_or_remember(feet);
    }

    // The members are in an order that packs them closely. The physics
    // engine is after what it is given to use and before the character,
    // which lives in it.
    JPH::JobSystemSingleThreaded jobs_{JPH::cMaxPhysicsJobs};
    // What makes the ground that is made as wanted, if any is, and what
    // says what has been placed.
    Ground ground_;
    Nearby nearby_;
    physics::BroadPhaseLayers broad_phase_layers_;
    physics::LayerVsBroadPhase layer_vs_broad_phase_;
    physics::LayerVsLayer layer_vs_layer_;
    JPH::PhysicsSystem physics_;
    JPH::Ref<JPH::CharacterVirtual> character_;
    std::uint64_t tick_ = 0;

    // The ground that is made as wanted: what is made of it now, and which
    // chunk it is gathered round.
    std::map<world::Cell, MadeGround> made_;
    std::vector<JPH::BodyID> made_bodies_;
    // The bodies that the pieces given at the start made, each with the
    // chunk it is the ground of.
    struct Still {
        JPH::BodyID body;
        world::Cell chunk;
    };
    std::vector<Still> still_;
    JPH::TempAllocatorImpl temp_{kTempAllocatorBytes};
    // How low the lowest piece of the made ground and of the ground given at
    // the start is, in cells.
    std::int32_t lowest_made_ = std::numeric_limits<std::int32_t>::max();
    std::int32_t lowest_still_ = std::numeric_limits<std::int32_t>::max();
    std::optional<world::Cell> ground_round_;
    // The groups of what has been placed that are gathered, by their ids.
    std::map<std::uint64_t, MadeGround> groups_;
    // The portals given at the start, and those of what has been placed that
    // are gathered.
    std::vector<world::Portal> portals_;
    std::vector<world::Portal> placed_portals_;
    // The locks likewise, the ID of the first door's body, and the bodies of
    // the doors that are shut.
    std::vector<world::Lock> locks_;
    std::vector<world::Lock> placed_locks_;
    std::uint32_t first_door_ = 0;
    std::vector<JPH::BodyID> door_bodies_;

    // Where everything is measured from: the lowest corner of a sector.
    world::Position origin_;
    Controller controller_;
    // The height, measured from the origin, below which a fall ends.
    float fall_ends_ = -1.0e9F;
};

Partition::Partition(const std::vector<world::Piece>& pieces, const world::Position& spawn,
                     Ground ground, std::vector<world::Portal> portals,
                     std::vector<world::Lock> locks, Nearby nearby)
    : state_(std::make_unique<State>(pieces, spawn, std::move(ground), std::move(portals),
                                     std::move(locks), std::move(nearby))) {}
Partition::~Partition() = default;

void Partition::carry(std::vector<std::uint64_t> keys, std::vector<std::uint64_t> doors) {
    state_->carry(std::move(keys), std::move(doors));
}

void Partition::step(const Input& input) {
    state_->step(input);
}

std::uint64_t Partition::tick() const {
    return state_->tick();
}

CharacterView Partition::character() const {
    return state_->character();
}

std::uint32_t Partition::falls() const {
    return state_->falls();
}

std::uint32_t Partition::portals() const {
    return state_->portals();
}

const std::vector<std::uint64_t>& Partition::keys() const {
    return state_->keys();
}

const std::vector<std::uint64_t>& Partition::doors() const {
    return state_->doors();
}

bool Partition::holds(std::uint64_t lock) const {
    return state_->holds(lock);
}

bool Partition::opened(std::uint64_t lock) const {
    return state_->opened(lock);
}

std::optional<float> Partition::ground_below(const world::Position& from, float reach) const {
    return state_->ground_below(from, reach);
}

Snapshot Partition::save() const {
    return state_->save();
}

bool Partition::restore(const Snapshot& snapshot) {
    return state_->restore(snapshot);
}

std::uint64_t Partition::hash() const {
    return state_->hash();
}

} // namespace sim
