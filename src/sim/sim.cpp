
#include "sim/sim.h"

#include "sim/body.h"
#include "sim/hash.h"

#include "physics/layers.h"

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Geometry/RayAABox.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorderImpl.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sim {

namespace {

// Scratch memory for the physics engine.
constexpr std::size_t kTempAllocatorBytes = std::size_t{4} << 20U;

JPH::Vec3 convert_to_jolt(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

world::Vec3 convert_from_jolt(JPH::Vec3 value) {
    return {value.GetX(), value.GetY(), value.GetZ()};
}

// Only things that never move, so that queries ignore characters.
class StillLayers final : public JPH::BroadPhaseLayerFilter {
public:
    [[nodiscard]] bool ShouldCollide(JPH::BroadPhaseLayer layer) const override {
        return layer == physics::kBroadPhaseStill;
    }
};
class StillBodies final : public JPH::ObjectLayerFilter {
public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer layer) const override {
        return layer == physics::kLayerStill;
    }
};

// Bodies in one partition.
constexpr JPH::uint kMostBodies = 8192;

// A partition has a slot for each chunk it may have ground for: its column,
// plus kGroundChunks on every side.
constexpr std::int32_t kSectorChunks = world::kSectorCells / world::kChunkCells;
constexpr std::int32_t kSlotsAcross = kSectorChunks + (2 * kGroundChunks);
constexpr std::uint32_t kSlots = kSlotsAcross * kSlotsAcross;

world::Sector get_column(world::Sector sector) {
    return {sector.x, 0, sector.z};
}

world::Cell get_chunk(const world::Position& position) {
    const world::Cell chunk = world::get_chunk(world::get_cell(position));
    return {chunk.x, 0, chunk.z};
}

bool is_same(const world::Position& a, const world::Position& b) {
    return a.sector == b.sector && a.offset == b.offset;
}

bool is_same(const world::Portal& a, const world::Portal& b) {
    return is_same(a.position, b.position) && is_same(a.to, b.to) && a.facing == b.facing &&
           a.quarter_turns == b.quarter_turns;
}

// The shape is measured from `corner`.
struct GroundShape {
    JPH::Ref<JPH::Shape> shape;
    world::Cell corner;
};

// `at` is the piece's position from the origin of the shapes.
void add_shape(JPH::StaticCompoundShapeSettings& shapes, const world::Piece& piece,
               world::Vec3 at) {
    if (piece.shape == world::Shape::Box && piece.rotation == world::Rotation{}) {
        const JPH::Vec3 half = convert_to_jolt(piece.size * 0.5F);
        shapes.AddShape(convert_to_jolt(at) + half, JPH::Quat::sIdentity(),
                        new JPH::BoxShape(half));
        return;
    }
    JPH::Array<JPH::Vec3> points;
    for (const world::Vec3 point : world::get_corners(piece)) {
        points.push_back(convert_to_jolt(world::rotate(piece.rotation, point)));
    }
    const JPH::ShapeSettings::ShapeResult hull = JPH::ConvexHullShapeSettings(points).Create();
    if (hull.HasError()) {
        throw std::runtime_error("could not make a collision shape for a piece: " +
                                 std::string(std::string_view(hull.GetError())));
    }
    shapes.AddShape(convert_to_jolt(at), JPH::Quat::sIdentity(), hull.Get());
}

void add_surface(JPH::StaticCompoundShapeSettings& shapes, const land::LandFaces& faces,
                 world::Vec3 at) {
    JPH::TriangleList triangles;
    triangles.reserve(faces.triangles.size());
    for (const std::array<world::Vec3, 3>& triangle : faces.triangles) {
        triangles.emplace_back(convert_to_jolt(triangle[0]), convert_to_jolt(triangle[1]),
                               convert_to_jolt(triangle[2]));
    }
    const JPH::ShapeSettings::ShapeResult mesh = JPH::MeshShapeSettings(triangles).Create();
    if (mesh.HasError()) {
        throw std::runtime_error("could not make a collision shape for the ground: " +
                                 std::string(std::string_view(mesh.GetError())));
    }
    shapes.AddShape(convert_to_jolt(at), JPH::Quat::sIdentity(), mesh.Get());
}

GroundShape make_group(const std::vector<world::Piece>& pieces) {
    if (pieces.empty()) {
        return {.shape = nullptr, .corner = {}};
    }
    world::Cell from = world::get_chunk(world::get_cell(pieces.front().position));
    for (const world::Piece& piece : pieces) {
        from.y = std::min(from.y, world::get_cell(world::get_bounds(piece).low).y);
    }
    JPH::StaticCompoundShapeSettings shapes;
    shapes.SetEmbedded();
    for (const world::Piece& piece : pieces) {
        add_shape(shapes, piece, world::get_offset(world::make_position(from), piece.position));
    }
    return {.shape = shapes.Create().Get(), .corner = from};
}

// Everything that partitions share. It does not change while they step.
struct SharedShapes {
    SharedShapes(const std::vector<world::Piece>& pieces, GroundSource ground_,
                 PlacedSource nearby_, std::vector<world::Portal> portals_)
        : ground_source(std::move(ground_)), placed_source(std::move(nearby_)),
          portals(std::move(portals_)) {
        for (const auto& [chunk, chunk_pieces] : world::split_by_chunk(pieces)) {
            JPH::StaticCompoundShapeSettings shapes;
            shapes.SetEmbedded();
            for (const world::Piece& piece : chunk_pieces) {
                add_shape(shapes, piece,
                          world::get_offset(world::make_position(chunk), piece.position));
                lowest_start_cell =
                    std::min(lowest_start_cell, world::get_cell(world::get_bounds(piece).low).y);
            }
            start_chunks.push_back({.chunk = chunk, .shape = shapes.Create().Get()});
        }
        character_settings = new JPH::CharacterVirtualSettings;
        character_settings->mShape =
            JPH::RotatedTranslatedShapeSettings(
                JPH::Vec3(0.0F, kCharacterHalfHeight + kCharacterRadius, 0.0F),
                JPH::Quat::sIdentity(),
                new JPH::CapsuleShape(kCharacterHalfHeight, kCharacterRadius))
                .Create()
                .Get();
        // Only contacts with the rounded bottom hold it up.
        character_settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -kCharacterRadius);
        // Jolt's sweep ignores this, so with it on the character can stop dead
        // where two slopes join.
        character_settings->mEnhancedInternalEdgeRemoval = false;
    }

    [[nodiscard]] JPH::Ref<JPH::CharacterVirtualSettings>
    make_character_settings(CharacterId id) const {
        JPH::Ref<JPH::CharacterVirtualSettings> settings =
            new JPH::CharacterVirtualSettings(*character_settings);
        // Jolt's ids have 32 bits. Objects use the upper half, and players the
        // lower.
        const std::uint64_t folded = (id ^ (id >> 32U)) * 0x9E3779B1U;
        settings->mID = JPH::CharacterID(
            !is_character(id)
                ? 0x80000000U | static_cast<std::uint32_t>((folded >> 16U) & 0x7FFFFFFFU)
                : static_cast<std::uint32_t>(id));
        return settings;
    }

    [[nodiscard]] bool has_sources() const {
        return ground_source || placed_source;
    }

    [[nodiscard]] const GroundShape& get_ground(world::Cell chunk) {
        const auto found = ground_shapes.find(chunk);
        if (found != ground_shapes.end()) {
            return found->second;
        }
        return ground_shapes.emplace(chunk, make_ground(chunk)).first->second;
    }

    [[nodiscard]] GroundShape make_ground(world::Cell chunk) const {
        const ChunkGround chunk_ground = ground_source(chunk);
        const bool surface = !chunk_ground.faces.triangles.empty();
        if (chunk_ground.pieces.empty() && !surface) {
            return {.shape = nullptr, .corner = chunk};
        }
        world::Cell from(chunk.x, std::numeric_limits<std::int32_t>::max(), chunk.z);
        for (const world::Piece& piece : chunk_ground.pieces) {
            from.y = std::min(from.y, world::get_cell(world::get_bounds(piece).low).y);
        }
        if (surface) {
            from.y = std::min(from.y, chunk_ground.faces.from.y);
        }
        JPH::StaticCompoundShapeSettings shapes;
        shapes.SetEmbedded();
        for (const world::Piece& piece : chunk_ground.pieces) {
            add_shape(shapes, piece, world::get_offset(world::make_position(from), piece.position));
        }
        if (surface) {
            add_surface(shapes, chunk_ground.faces,
                        world::get_offset(world::make_position(from),
                                          world::make_position(chunk_ground.faces.from)));
        }
        return {.shape = shapes.Create().Get(), .corner = from};
    }

    [[nodiscard]] const GroundShape& get_group(const PlacedPieces::Group& group) {
        const auto found = group_shapes.find(group.id);
        if (found != group_shapes.end()) {
            return found->second;
        }
        return group_shapes.emplace(group.id, make_group(group.pieces)).first->second;
    }

    // Ordered to pack closely.
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    GroundSource ground_source;
    PlacedSource placed_source;
    JPH::Ref<JPH::CharacterVirtualSettings> character_settings;
    std::vector<world::Portal> portals;
    struct StartChunk {
        world::Cell chunk;
        JPH::Ref<JPH::Shape> shape;
    };
    std::vector<StartChunk> start_chunks;
    std::map<world::Cell, GroundShape> ground_shapes;
    std::map<std::uint64_t, GroundShape> group_shapes;
    JPH::TempAllocatorImpl temp_allocator{kTempAllocatorBytes};
    std::int32_t lowest_start_cell = std::numeric_limits<std::int32_t>::max();
};

struct Character {
    CharacterId id = 0;
    JPH::Ref<JPH::CharacterVirtual> body;
    // The controls that its player held in the tick before.
    std::vector<std::string> held_controls;
    // Its position when the tick began.
    world::Vec3 start;
    // Set when it has gone through a portal this tick: the turn of the portal,
    // and its exit if that is over another column.
    std::optional<std::uint8_t> portal_turns;
    std::optional<world::Position> portal_exit;
};

// A character on its way to another partition.
struct CharacterTransfer {
    CharacterId id = 0;
    std::vector<std::string> held_controls;
    std::string body;
    world::Position position;
    bool through_portal = false;
    world::Sector from_column;
};

// A character as it was when the tick began.
struct CharacterMotion {
    CharacterId id = 0;
    world::Position feet;
    world::Vec3 velocity;
};

// Like Jolt's CharacterVsCharacterCollisionSimple, but it skips the character
// itself by id, because a copy of it is in the list.
class NearbyCharacters final : public JPH::CharacterVsCharacterCollision {
public:
    void CollideCharacter(const JPH::CharacterVirtual* character, JPH::RMat44Arg transform,
                          const JPH::CollideShapeSettings& base_settings, JPH::RVec3Arg base,
                          JPH::CollideShapeCollector& collector) const override {
        const JPH::Mat44 own_transform = transform.PostTranslated(-base).ToMat44();
        const JPH::Shape* shape = character->GetShape();
        JPH::CollideShapeSettings settings = base_settings;
        const JPH::AABox bounds = shape->GetWorldSpaceBounds(own_transform, JPH::Vec3::sOne());
        for (const JPH::CharacterVirtual* other : characters) {
            if (other->GetID() == character->GetID() || collector.ShouldEarlyOut()) {
                continue;
            }
            const JPH::Mat44 other_transform =
                other->GetCenterOfMassTransform().PostTranslated(-base).ToMat44();
            settings.mMaxSeparationDistance =
                base_settings.mMaxSeparationDistance + other->GetCharacterPadding();
            JPH::AABox other_bounds =
                other->GetShape()->GetWorldSpaceBounds(other_transform, JPH::Vec3::sOne());
            other_bounds.ExpandBy(JPH::Vec3::sReplicate(settings.mMaxSeparationDistance));
            if (!bounds.Overlaps(other_bounds)) {
                continue;
            }
            collector.SetUserData(reinterpret_cast<JPH::uint64>(other)); // NOLINT
            JPH::CollisionDispatch::sCollideShapeVsShape(
                shape, other->GetShape(), JPH::Vec3::sOne(), JPH::Vec3::sOne(), own_transform,
                other_transform, JPH::SubShapeIDCreator(), JPH::SubShapeIDCreator(), settings,
                collector);
        }
        collector.SetUserData(0);
    }

    void CastCharacter(const JPH::CharacterVirtual* character, JPH::RMat44Arg transform,
                       JPH::Vec3Arg direction, const JPH::ShapeCastSettings& base_settings,
                       JPH::RVec3Arg base, JPH::CastShapeCollector& collector) const override {
        const JPH::Mat44 own_transform = transform.PostTranslated(-base).ToMat44();
        const JPH::ShapeCast cast(character->GetShape(), JPH::Vec3::sOne(), own_transform,
                                  direction);
        const JPH::Vec3 middle = cast.mShapeWorldBounds.GetCenter();
        const JPH::Vec3 extent = cast.mShapeWorldBounds.GetExtent() +
                                 JPH::Vec3::sReplicate(base_settings.mExtraConvexRadius);
        JPH::ShapeCastSettings settings = base_settings;
        for (const JPH::CharacterVirtual* other : characters) {
            if (other->GetID() == character->GetID() || collector.ShouldEarlyOut()) {
                continue;
            }
            const JPH::Mat44 other_transform =
                other->GetCenterOfMassTransform().PostTranslated(-base).ToMat44();
            settings.mExtraConvexRadius =
                base_settings.mExtraConvexRadius + other->GetCharacterPadding();
            JPH::AABox other_bounds =
                other->GetShape()->GetWorldSpaceBounds(other_transform, JPH::Vec3::sOne());
            other_bounds.ExpandBy(extent + JPH::Vec3::sReplicate(other->GetCharacterPadding()));
            if (!JPH::RayAABoxHits(middle, direction, other_bounds.mMin, other_bounds.mMax)) {
                continue;
            }
            collector.SetUserData(reinterpret_cast<JPH::uint64>(other)); // NOLINT
            JPH::CollisionDispatch::sCastShapeVsShapeWorldSpace(
                cast, settings, other->GetShape(), JPH::Vec3::sOne(), {}, other_transform,
                JPH::SubShapeIDCreator(), JPH::SubShapeIDCreator(), collector);
        }
        collector.SetUserData(0);
    }

    std::vector<const JPH::CharacterVirtual*> characters;
};

class NoPushListener final : public JPH::CharacterContactListener {
public:
    void OnCharacterContactAdded(const JPH::CharacterVirtual* /*character*/,
                                 const JPH::CharacterContact& /*contact*/,
                                 JPH::CharacterContactSettings& settings) override {
        settings.mCanPushCharacter = false;
    }
    void OnCharacterContactPersisted(const JPH::CharacterVirtual* /*character*/,
                                     const JPH::CharacterContact& /*contact*/,
                                     JPH::CharacterContactSettings& settings) override {
        settings.mCanPushCharacter = false;
    }
};

std::string save_body(const JPH::CharacterVirtual& body) {
    JPH::StateRecorderImpl recorder;
    body.SaveState(recorder);
    return recorder.GetData();
}

// The characters in one column, and the ground near them.
class Partition {
public:
    Partition(SharedShapes& shared, world::Sector column)
        : shared_(shared), column_(column),
          origin_(world::make_position(world::get_first_cell(column))) {
        physics_.Init(kMostBodies, 0, 4096, 4096, broad_phase_layers_, layer_vs_broad_phase_,
                      layer_vs_layer_);
        // The same pieces must always get the same ids, or machines would
        // differ.
        std::uint32_t id = 0;
        for (const SharedShapes::StartChunk& still : shared_.start_chunks) {
            add_body(still.shape, get_corner(still.chunk), id);
            id += 1;
        }
        first_ground_id_ = id;
        first_solid_id_ = first_ground_id_ + kSlots;
        update_solid_bodies();
        finish_ground_change();
    }
    ~Partition() = default;
    Partition(const Partition&) = delete;
    Partition& operator=(const Partition&) = delete;
    Partition(Partition&&) = delete;
    Partition& operator=(Partition&&) = delete;

    [[nodiscard]] const world::Position& get_origin() const {
        return origin_;
    }
    [[nodiscard]] bool is_empty() const {
        return characters_.empty();
    }
    [[nodiscard]] const std::vector<Character>& get_characters() const {
        return characters_;
    }
    [[nodiscard]] std::vector<world::Cell> get_chunks() const {
        std::vector<world::Cell> chunks;
        chunks.reserve(slots_.size());
        for (const std::int32_t slot : slots_) {
            chunks.push_back(get_chunk_in_slot(slot));
        }
        return chunks;
    }
    [[nodiscard]] const std::vector<std::uint64_t>& get_groups() const {
        return groups_;
    }

    Character& add_character(CharacterId id, world::Vec3 feet) {
        const auto at = std::ranges::lower_bound(characters_, id, {}, &Character::id);
        Character& character = *characters_.insert(at, Character{});
        character.id = id;
        character.body =
            new JPH::CharacterVirtual(shared_.make_character_settings(id), convert_to_jolt(feet),
                                      JPH::Quat::sIdentity(), &physics_);
        return character;
    }

    // Returns false if the physics engine rejects it.
    [[nodiscard]] bool restore_character(const Snapshot::Character& saved) {
        Character& character = add_character(saved.id, {});
        character.held_controls = saved.held_controls;
        return restore_body(*character.body, saved.body);
    }

    void receive_character(const CharacterTransfer& transfer, const world::Position& old_origin) {
        Character& character = add_character(transfer.id, {});
        character.held_controls = transfer.held_controls;
        static_cast<void>(restore_body(*character.body, transfer.body));
        if (transfer.through_portal) {
            const world::Vec3 position = world::get_offset(origin_, transfer.position);
            character.body->SetPosition(convert_to_jolt(position));
        } else {
            // Exact, because origins are whole sectors apart.
            const world::Vec3 shift = world::get_offset(origin_, old_origin);
            character.body->SetPosition(character.body->GetPosition() + convert_to_jolt(shift));
        }
    }

    void remove_character(CharacterId id) {
        std::erase_if(characters_, [&](const Character& each) { return each.id == id; });
    }

    void clear() {
        characters_.clear();
    }

    [[nodiscard]] const Character& get_character(CharacterId id) const {
        const auto at = std::ranges::lower_bound(characters_, id, {}, &Character::id);
        if (at == characters_.end() || at->id != id) {
            throw std::out_of_range("the partition does not have this character");
        }
        return *at;
    }
    [[nodiscard]] Character& get_character(CharacterId id) {
        return const_cast<Character&>(std::as_const(*this).get_character(id)); // NOLINT
    }

    // Leaves out what only its object says: the facing and the modes.
    [[nodiscard]] CharacterView get_view(const Character& character) const {
        const bool is_standing = is_on_ground(character);
        return {
            .feet = get_feet(character),
            .velocity = convert_from_jolt(character.body->GetLinearVelocity()),
            .facing = {},
            .on_ground = is_standing,
            .ground_up = is_standing ? convert_from_jolt(get_ground_normal(character))
                                     : world::Vec3(0.0F, 1.0F, 0.0F),
            .modes = 0,
        };
    }

    [[nodiscard]] std::optional<float> measure_ground_below(const world::Position& from,
                                                            float reach) const {
        return measure_ground_below(world::get_offset(origin_, from), reach);
    }

    // Finds what never moves straight below a position, within `reach`.
    [[nodiscard]] std::optional<world::Position> find_ground(const world::Position& from,
                                                             float reach) const {
        const JPH::RRayCast ray(convert_to_jolt(world::get_offset(origin_, from)),
                                JPH::Vec3(0.0F, -reach, 0.0F));
        JPH::RayCastResult hit;
        if (!physics_.GetNarrowPhaseQuery().CastRay(ray, hit, StillLayers(), StillBodies())) {
            return std::nullopt;
        }
        return world::add_offset(from, {0.0F, -hit.mFraction * reach, 0.0F});
    }

    [[nodiscard]] float measure_clear_distance(const world::Position& from, world::Vec3 offset,
                                               float radius) const {
        const float length =
            std::sqrt((offset.x * offset.x) + (offset.y * offset.y) + (offset.z * offset.z));
        if (length <= 0.0F) {
            return 0.0F;
        }
        const JPH::SphereShape ball(radius);
        ball.SetEmbedded();
        const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
            &ball, JPH::Vec3::sReplicate(1.0F),
            JPH::RMat44::sTranslation(convert_to_jolt(world::get_offset(origin_, from))),
            convert_to_jolt(offset));
        const JPH::ShapeCastSettings settings;
        JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> hit;
        physics_.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), hit,
                                                 StillLayers(), StillBodies());
        return hit.HadHit() ? hit.mHit.mFraction * length : length;
    }

    void collect_motions(std::vector<CharacterMotion>& motions) const {
        for (const Character& character : characters_) {
            motions.push_back({
                .id = character.id,
                .feet = get_feet(character),
                .velocity = convert_from_jolt(character.body->GetLinearVelocity()),
            });
        }
    }

    // Makes characters here collide with those in this column and the next
    // ones. With no `motions`, they do not collide.
    void set_nearby_characters(const std::vector<CharacterMotion>* motions) {
        nearby_characters_.characters.clear();
        std::map<CharacterId, JPH::Ref<JPH::CharacterVirtual>> bodies;
        for (const CharacterMotion& other :
             motions != nullptr ? *motions : std::vector<CharacterMotion>()) {
            const world::Sector sector = other.feet.sector;
            if (std::abs(sector.x - column_.x) > 1 || std::abs(sector.z - column_.z) > 1) {
                continue;
            }
            const JPH::Vec3 position = convert_to_jolt(world::get_offset(origin_, other.feet));
            const auto found = nearby_bodies_.find(other.id);
            JPH::Ref<JPH::CharacterVirtual> body;
            if (found != nearby_bodies_.end()) {
                body = found->second;
            } else {
                body = new JPH::CharacterVirtual(shared_.make_character_settings(other.id),
                                                 position, JPH::Quat::sIdentity(), &physics_);
            }
            body->SetPosition(position);
            body->SetLinearVelocity(convert_to_jolt(other.velocity));
            nearby_characters_.characters.push_back(body.GetPtr());
            bodies.emplace(other.id, std::move(body));
        }
        nearby_bodies_ = std::move(bodies);
        for (const Character& character : characters_) {
            character.body->SetCharacterVsCharacterCollision(
                motions != nullptr ? &nearby_characters_ : nullptr);
            character.body->SetListener(motions != nullptr ? &no_push_listener_ : nullptr);
        }
    }

    void set_solid_boxes(std::vector<SolidBox> boxes) {
        if (boxes != solid_boxes_) {
            solid_boxes_ = std::move(boxes);
            update_solid_bodies();
        }
    }

    // All bodies are always removed and added again with the same ids, so that
    // the physics state does not depend on what was there before.
    void update_solid_bodies() {
        remove_bodies(solid_bodies_);
        std::uint32_t id = first_solid_id_;
        for (const SolidBox& box : solid_boxes_) {
            const JPH::Vec3 half = convert_to_jolt(box.size * 0.5F);
            const JPH::Ref<JPH::Shape> shape = new JPH::BoxShape(half);
            solid_bodies_.push_back(add_body(
                shape, world::get_offset(origin_, box.corner) + convert_from_jolt(half), id++));
        }
        if (!solid_boxes_.empty()) {
            physics_.OptimizeBroadPhase();
        }
    }

    // Finds its character each time, because the list of them changes.
    class CharacterBody final : public Body {
    public:
        CharacterBody(Partition& partition, CharacterId id) : partition_(partition), id_(id) {}

        [[nodiscard]] CharacterId get_id() const {
            return id_;
        }

        [[nodiscard]] world::Position get_position() const override {
            return partition_.get_feet(get_character());
        }
        void set_position(const world::Position& position) override {
            get_body().SetPosition(
                convert_to_jolt(world::get_offset(partition_.origin_, position)));
        }
        [[nodiscard]] world::Vec3 get_velocity() const override {
            return convert_from_jolt(get_character().body->GetLinearVelocity());
        }
        void set_velocity(world::Vec3 velocity) override {
            get_body().SetLinearVelocity(convert_to_jolt(velocity));
        }
        [[nodiscard]] bool is_on_ground() const override {
            return Partition::is_on_ground(get_character());
        }
        [[nodiscard]] world::Vec3 get_ground_normal() const override {
            return convert_from_jolt(Partition::get_ground_normal(get_character()));
        }
        void move(world::Vec3 velocity, float gravity, float step_up) override {
            JPH::CharacterVirtual& body = get_body();
            const JPH::DefaultBroadPhaseLayerFilter broad_phase =
                partition_.physics_.GetDefaultBroadPhaseLayerFilter(physics::kLayerMoving);
            const JPH::DefaultObjectLayerFilter layers =
                partition_.physics_.GetDefaultLayerFilter(physics::kLayerMoving);
            body.SetLinearVelocity(convert_to_jolt(velocity));
            JPH::CharacterVirtual::ExtendedUpdateSettings settings;
            settings.mStickToFloorStepDown = JPH::Vec3::sZero(); // done by the script instead
            settings.mWalkStairsStepUp = JPH::Vec3(0.0F, step_up, 0.0F);
            body.ExtendedUpdate(kTickSeconds, JPH::Vec3(0.0F, -gravity, 0.0F), settings,
                                broad_phase, layers, {}, {}, partition_.shared_.temp_allocator);
        }
        void stick_to_ground(float max_drop) override {
            const JPH::DefaultBroadPhaseLayerFilter broad_phase =
                partition_.physics_.GetDefaultBroadPhaseLayerFilter(physics::kLayerMoving);
            const JPH::DefaultObjectLayerFilter layers =
                partition_.physics_.GetDefaultLayerFilter(physics::kLayerMoving);
            get_body().StickToFloor(JPH::Vec3(0.0F, -max_drop, 0.0F), broad_phase, layers, {}, {},
                                    partition_.shared_.temp_allocator);
        }
        [[nodiscard]] bool has_fallen() const override {
            return get_character().body->GetPosition().GetY() < partition_.fall_limit_;
        }
        [[nodiscard]] std::optional<world::Position> find_ground(const world::Position& from,
                                                                 float reach) const override {
            return partition_.find_ground(from, reach);
        }
        [[nodiscard]] float measure_clear_distance(const world::Position& from, world::Vec3 offset,
                                                   float radius) const override {
            return partition_.measure_clear_distance(from, offset, radius);
        }

    private:
        [[nodiscard]] const Character& get_character() const {
            return std::as_const(partition_).get_character(id_);
        }
        [[nodiscard]] JPH::CharacterVirtual& get_body() {
            return *partition_.get_character(id_).body;
        }

        Partition& partition_;
        CharacterId id_;
    };

    // Remembers where each character is before any of them moves.
    void begin_tick() {
        for (Character& character : characters_) {
            character.start = convert_from_jolt(character.body->GetPosition());
            character.portal_turns.reset();
        }
    }

    // Call once the scripts have moved the characters. `inputs` are kept for
    // the next tick.
    void finish_tick(const Inputs& inputs) {
        physics_.Update(kTickSeconds, 1, &shared_.temp_allocator, &shared_.jobs);
        for (Character& character : characters_) {
            use_portals(character, character.start);
            const auto input = inputs.find(character.id);
            character.held_controls = input == inputs.end() ? std::vector<std::string>()
                                                            : get_held_controls(input->second);
        }
    }

    // Removes the characters that ended the tick over another column.
    void take_transfers(std::vector<CharacterTransfer>& transfers) {
        for (Character& character : characters_) {
            const world::Position position = character.portal_exit.value_or(get_feet(character));
            if (get_column(position.sector) != column_) {
                transfers.push_back({
                    .id = character.id,
                    .held_controls = character.held_controls,
                    .body = save_body(*character.body),
                    .position = position,
                    .through_portal = character.portal_exit.has_value(),
                    .from_column = column_,
                });
                character.body = nullptr;
            }
        }
        std::erase_if(characters_, [](const Character& each) { return each.body == nullptr; });
    }

    void update_surroundings(bool force = false) {
        if (!shared_.has_sources()) {
            return;
        }
        std::vector<world::Cell> centers;
        for (const Character& character : characters_) {
            const world::Cell center = get_chunk(get_feet(character));
            if (std::ranges::find(centers, center) == centers.end()) {
                centers.push_back(center);
            }
        }
        std::set<std::int32_t> slots = find_slots(centers);
        if (slots == slots_ && !force) {
            return;
        }
        remove_bodies(solid_bodies_);
        remove_bodies(ground_bodies_);
        slots_ = std::move(slots);
        lowest_ground_cell_ = std::numeric_limits<std::int32_t>::max();
        add_ground();
        add_placed(centers);
        update_solid_bodies();
        finish_ground_change();
    }

private:
    [[nodiscard]] std::set<std::int32_t> find_slots(const std::vector<world::Cell>& centers) const {
        std::set<std::int32_t> slots;
        for (const world::Cell center : centers) {
            for (std::int32_t south = -kGroundChunks; south <= kGroundChunks; ++south) {
                for (std::int32_t east = -kGroundChunks; east <= kGroundChunks; ++east) {
                    slots.insert(get_slot(center + world::Cell(east * world::kChunkCells, 0,
                                                               south * world::kChunkCells)));
                }
            }
        }
        return slots;
    }

    // Each chunk's body has an id made from its slot.
    void add_ground() {
        if (!shared_.ground_source) {
            return;
        }
        for (const std::int32_t slot : slots_) {
            const GroundShape& ground = shared_.get_ground(get_chunk_in_slot(slot));
            if (ground.shape != nullptr) {
                lowest_ground_cell_ = std::min(lowest_ground_cell_, ground.corner.y);
                ground_bodies_.push_back(
                    add_body(ground.shape, get_corner(ground.corner),
                             first_ground_id_ + static_cast<std::uint32_t>(slot)));
            }
        }
    }

    // Groups get the ids after the ground's.
    void add_placed(const std::vector<world::Cell>& centers) {
        placed_portals_.clear();
        groups_.clear();
        first_solid_id_ = first_ground_id_ + kSlots;
        if (!shared_.placed_source) {
            return;
        }
        const world::Cell reach(kGroundChunks * world::kChunkCells, 0,
                                kGroundChunks * world::kChunkCells);
        const world::Cell chunk(world::kChunkCells, 0, world::kChunkCells);
        for (const world::Cell center : centers) {
            const PlacedPieces placed =
                shared_.placed_source(center - reach, center + reach + chunk);
            for (const PlacedPieces::Group& group : placed.groups) {
                add_group(group);
            }
            for (const world::Portal& portal : placed.portals) {
                if (std::ranges::none_of(placed_portals_, [&](const world::Portal& each) {
                        return is_same(each, portal);
                    })) {
                    placed_portals_.push_back(portal);
                }
            }
        }
    }

    void add_group(const PlacedPieces::Group& group) {
        if (std::ranges::find(groups_, group.id) != groups_.end()) {
            return;
        }
        groups_.push_back(group.id);
        const GroundShape& ground = shared_.get_group(group);
        if (ground.shape != nullptr) {
            lowest_ground_cell_ = std::min(lowest_ground_cell_, ground.corner.y);
            ground_bodies_.push_back(
                add_body(ground.shape, get_corner(ground.corner), first_solid_id_));
        }
        first_solid_id_ += 1;
    }

    [[nodiscard]] world::Vec3 get_corner(world::Cell cell) const {
        return world::get_offset(origin_, world::make_position(cell));
    }

    [[nodiscard]] world::Position get_feet(const Character& character) const {
        return world::add_offset(origin_, convert_from_jolt(character.body->GetPosition()));
    }

    [[nodiscard]] std::int32_t get_slot(world::Cell chunk) const {
        const world::Cell offset = chunk - world::get_first_cell(column_);
        return (((offset.z / world::kChunkCells) + kGroundChunks) * kSlotsAcross) +
               (offset.x / world::kChunkCells) + kGroundChunks;
    }
    [[nodiscard]] world::Cell get_chunk_in_slot(std::int32_t slot) const {
        const world::Cell first = world::get_first_cell(column_);
        return {first.x + (((slot % kSlotsAcross) - kGroundChunks) * world::kChunkCells), 0,
                first.z + (((slot / kSlotsAcross) - kGroundChunks) * world::kChunkCells)};
    }

    static bool restore_body(JPH::CharacterVirtual& body, const std::string& saved) {
        JPH::StateRecorderImpl recorder;
        recorder.WriteBytes(saved.data(), saved.size());
        body.RestoreState(recorder);
        return !recorder.IsFailed();
    }

    [[nodiscard]] std::optional<float> measure_ground_below(world::Vec3 from, float reach) const {
        const JPH::RRayCast ray(convert_to_jolt(from), JPH::Vec3(0.0F, -reach, 0.0F));
        JPH::RayCastResult hit;
        if (!physics_.GetNarrowPhaseQuery().CastRay(ray, hit)) {
            return std::nullopt;
        }
        return hit.mFraction * reach;
    }

    JPH::BodyID add_body(const JPH::Shape* shape, world::Vec3 at, std::uint32_t id) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        const JPH::BodyCreationSettings settings(shape, convert_to_jolt(at), JPH::Quat::sIdentity(),
                                                 JPH::EMotionType::Static, physics::kLayerStill);
        const JPH::Body* body = bodies.CreateBodyWithID(physics::make_body_id(id), settings);
        if (body == nullptr) {
            throw std::runtime_error("a partition has too much ground");
        }
        bodies.AddBody(body->GetID(), JPH::EActivation::DontActivate);
        return body->GetID();
    }

    void remove_bodies(std::vector<JPH::BodyID>& ids) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        for (const JPH::BodyID body : ids) {
            bodies.RemoveBody(body);
            bodies.DestroyBody(body);
        }
        ids.clear();
    }

    void finish_ground_change() {
        physics_.OptimizeBroadPhase();
        const std::int32_t lowest = std::min(shared_.lowest_start_cell, lowest_ground_cell_);
        if (lowest != std::numeric_limits<std::int32_t>::max()) {
            fall_limit_ = get_corner({0, lowest, 0}).y - kFallDepth;
        }
    }

    [[nodiscard]] static bool is_on_ground(const Character& character) {
        return character.body->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    }

    // Jolt also reports the ground as a wall that the character is wedged
    // against, or as an average of walls. Treat those as level ground.
    [[nodiscard]] static JPH::Vec3 get_ground_normal(const Character& character) {
        const JPH::Vec3 normal = character.body->GetGroundNormal();
        // Written so that a NaN counts as too steep.
        if (normal.GetY() >= character.body->GetCosMaxSlopeAngle()) {
            return normal;
        }
        return JPH::Vec3::sAxisY();
    }

    // Moves the character if its middle passed through a portal this tick.
    // `before` is its old position.
    void use_portals(Character& character, world::Vec3 before) const {
        character.portal_exit.reset();
        if (shared_.portals.empty() && placed_portals_.empty()) {
            return;
        }
        const world::Vec3 lift(0.0F, kCharacterHalfHeight + kCharacterRadius, 0.0F);
        const world::Position old_feet = get_feet(character);
        const world::Position from = world::add_offset(origin_, before + lift);
        const world::Position to = world::add_offset(old_feet, lift);
        const world::Portal* entered = nullptr;
        const std::vector<world::Portal>& level_portals = shared_.portals;
        for (const std::vector<world::Portal>* portals : {&level_portals, &placed_portals_}) {
            for (const world::Portal& portal : *portals) {
                if (entered == nullptr && world::is_portal_crossed(portal, from, to)) {
                    entered = &portal;
                }
            }
        }
        if (entered == nullptr) {
            return;
        }
        const world::Position exit = world::get_exit_position(*entered, old_feet);
        const world::Vec3 velocity = world::rotate_quarters(
            convert_from_jolt(character.body->GetLinearVelocity()), entered->quarter_turns);
        character.body->SetLinearVelocity(convert_to_jolt(velocity));
        character.portal_turns = entered->quarter_turns;
        if (get_column(exit.sector) != column_) {
            character.portal_exit = exit;
            return;
        }
        character.body->SetPosition(convert_to_jolt(world::get_offset(origin_, exit)));
    }

    SharedShapes& shared_;
    world::Sector column_;
    world::Position origin_;
    physics::BroadPhaseLayers broad_phase_layers_;
    physics::LayerVsBroadPhase layer_vs_broad_phase_;
    physics::LayerVsLayer layer_vs_layer_;
    JPH::PhysicsSystem physics_;
    // Lowest id first. Declared after physics_, which they live in.
    std::vector<Character> characters_;
    // Copies of the characters nearby, as they were when the tick began.
    std::map<CharacterId, JPH::Ref<JPH::CharacterVirtual>> nearby_bodies_;
    NearbyCharacters nearby_characters_;
    NoPushListener no_push_listener_;

    // The chunks that have ground now.
    std::set<std::int32_t> slots_;
    std::vector<JPH::BodyID> ground_bodies_;
    // In the order of their bodies' ids.
    std::vector<std::uint64_t> groups_;
    std::int32_t lowest_ground_cell_ = std::numeric_limits<std::int32_t>::max();
    std::vector<world::Portal> placed_portals_;
    std::vector<SolidBox> solid_boxes_;
    std::uint32_t first_ground_id_ = 0;
    std::uint32_t first_solid_id_ = 0;
    std::vector<JPH::BodyID> solid_bodies_;
    float fall_limit_ = -1.0e9F;
};

} // namespace

// A character with this value set to true is flying: nothing collides with
// it, and it does not count as standing.
constexpr std::string_view kFlyingName = "flying";
constexpr std::string_view kFallsName = "falls";

class Simulation::State final : public Bodies {
public:
    State(const std::vector<world::Piece>& pieces, GroundSource ground,
          std::vector<world::Portal> portals, PlacedSource nearby, Kinds kinds)
        : shared_(pieces, std::move(ground), std::move(nearby), std::move(portals)),
          objects_(std::move(kinds)) {
        objects_.set_bodies(*this);
    }

    [[nodiscard]] Body* find_body(ObjectId id) override {
        // Scripts ask for the same body many times in a turn.
        if (turn_body_ && turn_body_->get_id() == id) {
            return &*turn_body_;
        }
        const auto column = column_of_character_.find(id);
        if (column == column_of_character_.end()) {
            return nullptr;
        }
        return &turn_body_.emplace(*partitions_.at(column->second), id);
    }

    bool send_request(CharacterId id, std::string name, Values values) {
        return objects_.send_request(id, std::move(name), std::move(values));
    }

    [[nodiscard]] bool is_flying(ObjectId id) const {
        const Value* flying = objects_.get_value(id, kFlyingName);
        const bool* on = flying != nullptr ? std::get_if<bool>(flying) : nullptr;
        return on != nullptr && *on;
    }

    // Zero if the object has no such number.
    [[nodiscard]] std::uint32_t get_count(ObjectId id, std::string_view name) const {
        const Value* value = objects_.get_value(id, name);
        const double* count = value != nullptr ? std::get_if<double>(value) : nullptr;
        return count != nullptr && *count > 0.0 ? static_cast<std::uint32_t>(*count) : 0;
    }

    [[nodiscard]] CharacterView get_view(CharacterId id) const {
        CharacterView view = get_partition_of(id).get_view(get_character(id));
        const Value* facing = objects_.get_value(id, kFacing);
        const auto* way = facing != nullptr ? std::get_if<world::Vec3>(facing) : nullptr;
        view.facing = way != nullptr ? *way : world::Vec3(1.0F, 0.0F, 0.0F);
        if (is_flying(id)) {
            view.modes = kFlying;
            view.on_ground = false;
            view.ground_up = {0.0F, 1.0F, 0.0F};
        }
        return view;
    }

    void send_to_partition(const world::Position& position, std::string name, Values values) {
        objects_.send_to_partition(position, std::move(name), std::move(values));
    }

    void restore_objects(const ObjectsState& state) {
        objects_.restore(state);
        update_surroundings();
    }

    void set_storage(ColumnStorage& storage) {
        objects_.set_storage(storage);
    }

    void load_column(ColumnContents contents) {
        objects_.load_column(std::move(contents));
        update_surroundings();
    }

    [[nodiscard]] const Objects& get_objects() const {
        return objects_;
    }

    void put_object(ObjectId object, const world::Position& position) {
        objects_.put_object(object, position);
        update_surroundings();
    }

    void add_character(CharacterObjects added) {
        const CharacterId id = added.character.id;
        if (!is_character(id)) {
            throw std::invalid_argument("the id is not a character's");
        }
        if (column_of_character_.contains(id)) {
            throw std::invalid_argument("the character is already in the simulation");
        }
        const world::Position at = world::normalize(added.character.position);
        const world::Sector column = get_column(at.sector);
        Partition& partition = open_partition(column);
        partition.add_character(id, world::get_offset(partition.get_origin(), at));
        column_of_character_[id] = column;
        objects_.add_character(std::move(added));
        update_surroundings();
    }

    CharacterObjects remove_character(CharacterId id) {
        if (!is_character(id)) {
            throw std::invalid_argument("the id is not a character's");
        }
        const world::Sector column = column_of_character_.at(id);
        partitions_.at(column)->remove_character(id);
        column_of_character_.erase(id);
        remove_empty_partitions();
        update_surroundings();
        return objects_.take_character(id);
    }

    void set_modes(CharacterId id, std::uint8_t modes) {
        objects_.set_object_value(id, kFlyingName, (modes & kFlying) != 0 ? Value(true) : Value());
    }

    void use_granted_ids() {
        objects_.use_granted_ids();
    }

    void grant_ids(world::Sector column, IdRange range) {
        objects_.grant_ids(column, range);
    }

    void set_grant_callback(std::function<void(world::Sector, IdRange)> on_grant) {
        objects_.set_grant_callback(std::move(on_grant));
    }

    // Each player's controls in this tick, and those held in the one before.
    [[nodiscard]] std::map<ObjectId, Controls> get_controls(const Inputs& inputs) const {
        std::map<ObjectId, Controls> controls;
        for (const auto& [column, partition] : partitions_) {
            for (const Character& character : partition->get_characters()) {
                if (is_character(character.id)) {
                    const auto input = inputs.find(character.id);
                    controls[character.id] = {
                        .now = input == inputs.end() ? Input{} : input->second,
                        .held_before = character.held_controls,
                    };
                }
            }
        }
        return controls;
    }

    void step(const Inputs& inputs, const Rules& rules) {
        std::vector<CharacterMotion> motions;
        if (rules.characters_collide) {
            for (const auto& [column, partition] : partitions_) {
                partition->collect_motions(motions);
            }
            std::erase_if(motions, [&](const CharacterMotion& each) { return is_flying(each.id); });
            std::ranges::sort(motions, {}, &CharacterMotion::id);
        }
        for (const auto& [column, partition] : partitions_) {
            partition->set_nearby_characters(rules.characters_collide ? &motions : nullptr);
        }
        crossings_.clear();
        objects_.begin_tick();
        for (const auto& [column, partition] : partitions_) {
            partition->begin_tick();
        }
        // The scripts move the bodies in their turns.
        objects_.take_turns(get_controls(inputs));
        turn_body_.reset();
        for (const auto& [column, partition] : partitions_) {
            partition->finish_tick(inputs);
        }
        objects_.end_tick();
        for (const auto& [column, partition] : partitions_) {
            for (const Character& character : partition->get_characters()) {
                if (character.portal_turns) {
                    objects_.apply_portal_turn(character.id, *character.portal_turns);
                }
            }
        }
        // Ordered by old column and then id, so that every machine does the
        // same.
        std::vector<CharacterTransfer> transfers;
        for (const auto& [column, partition] : partitions_) {
            partition->take_transfers(transfers);
        }
        for (const CharacterTransfer& transfer : transfers) {
            const world::Position old_origin =
                world::make_position(world::get_first_cell(transfer.from_column));
            const world::Sector column = get_column(transfer.position.sector);
            open_partition(column).receive_character(transfer, old_origin);
            column_of_character_[transfer.id] = column;
            if (transfer.through_portal) {
                crossings_.emplace_back(transfer.from_column, column);
            }
        }
        crossings_.append_range(objects_.get_crossings());
        for (const auto& [column, partition] : partitions_) {
            for (const Character& character : partition->get_characters()) {
                const CharacterView view = partition->get_view(character);
                objects_.update_motion(character.id, view.feet, view.velocity);
            }
        }
        update_walkers();
        remove_empty_partitions();
        update_surroundings();
        tick_ += 1;
    }

    [[nodiscard]] std::uint64_t get_tick() const {
        return tick_;
    }

    [[nodiscard]] const Partition& get_partition_of(CharacterId id) const {
        return *partitions_.at(column_of_character_.at(id));
    }

    [[nodiscard]] const Character& get_character(CharacterId id) const {
        return get_partition_of(id).get_character(id);
    }

    [[nodiscard]] Snapshot save() const {
        Snapshot snapshot;
        snapshot.tick = tick_;
        snapshot.objects = objects_.save();
        for (const auto& [column, partition] : partitions_) {
            for (const Character& character : partition->get_characters()) {
                snapshot.characters.push_back({
                    .id = character.id,
                    .column = column,
                    .held_controls = character.held_controls,
                    .body = save_body(*character.body),
                });
            }
        }
        std::ranges::sort(snapshot.characters, {}, &Snapshot::Character::id);
        return snapshot;
    }

    [[nodiscard]] bool restore(const Snapshot& snapshot) {
        for (const auto& [column, partition] : partitions_) {
            partition->clear();
        }
        column_of_character_.clear();
        objects_.restore(snapshot.objects);
        bool restored = true;
        for (const Snapshot::Character& character : snapshot.characters) {
            restored = open_partition(character.column).restore_character(character) && restored;
            column_of_character_[character.id] = character.column;
        }
        remove_empty_partitions();
        update_surroundings();
        tick_ = snapshot.tick;
        return restored;
    }

    [[nodiscard]] std::vector<Snapshot::Character> save_characters(world::Sector column) const {
        std::vector<Snapshot::Character> saved;
        if (const auto found = partitions_.find(column); found != partitions_.end()) {
            for (const Character& character : found->second->get_characters()) {
                saved.push_back({
                    .id = character.id,
                    .column = column,
                    .held_controls = character.held_controls,
                    .body = save_body(*character.body),
                });
            }
        }
        std::ranges::sort(saved, {}, &Snapshot::Character::id);
        return saved;
    }

    [[nodiscard]] std::vector<world::Sector> get_occupied_columns() const {
        std::set<world::Sector> all;
        for (const world::Sector column : objects_.get_occupied_columns()) {
            all.insert(column);
        }
        for (const auto& [column, partition] : partitions_) {
            all.insert(column);
        }
        return {all.begin(), all.end()};
    }

    [[nodiscard]] std::vector<world::Sector> find_waking_columns() const {
        const std::set<world::Sector> awake = objects_.find_waking_columns();
        return {awake.begin(), awake.end()};
    }

    [[nodiscard]] ColumnSnapshot save_column(world::Sector column) const {
        return {
            .objects = objects_.save_column(column),
            .characters = save_characters(column),
        };
    }

    void clear_column(world::Sector column) {
        objects_.drop_column(column);
        if (const auto found = partitions_.find(column); found != partitions_.end()) {
            for (const Snapshot::Character& character : save_characters(column)) {
                found->second->remove_character(character.id);
                column_of_character_.erase(character.id);
            }
        }
    }

    void drop_column(world::Sector column) {
        clear_column(column);
        remove_empty_partitions();
        update_surroundings();
    }

    void restore_column(ColumnSnapshot saved) {
        const world::Sector column = saved.objects.column;
        clear_column(column);
        for (const Snapshot::Character& character : saved.characters) {
            if (const auto found = column_of_character_.find(character.id);
                found != column_of_character_.end()) {
                partitions_.at(found->second)->remove_character(character.id);
                column_of_character_.erase(found);
            }
        }
        objects_.restore_column(std::move(saved.objects));
        for (Snapshot::Character& character : saved.characters) {
            character.column = column;
            static_cast<void>(open_partition(column).restore_character(character));
            column_of_character_[character.id] = column;
        }
        remove_empty_partitions();
        update_surroundings();
    }

    [[nodiscard]] const std::vector<std::pair<world::Sector, world::Sector>>&
    get_crossings() const {
        return crossings_;
    }

    [[nodiscard]] std::uint64_t hash(world::Sector column) const {
        std::uint64_t hash = objects_.hash_column(kHashStart, column);
        for (const Snapshot::Character& character : save_characters(column)) {
            hash = hash_bytes(hash, character.id, 8);
            hash = hash_bytes(hash, character.held_controls.size(), 4);
            for (const std::string& name : character.held_controls) {
                hash = hash_bytes(hash, name.size(), 4);
                for (const char c : name) {
                    hash = hash_bytes(hash, static_cast<unsigned char>(c), 1);
                }
            }
            for (const char c : character.body) {
                hash = hash_bytes(hash, static_cast<unsigned char>(c), 1);
            }
        }
        return hash;
    }

    // Positions are relative to the first column.
    [[nodiscard]] std::uint64_t hash(const std::vector<world::Sector>& columns) const {
        std::uint64_t hash = hash_bytes(kHashStart, tick_, 8);
        for (const world::Sector column : columns) {
            hash = hash_bytes(hash, static_cast<std::uint32_t>(column.x - columns.front().x), 4);
            hash = hash_bytes(hash, static_cast<std::uint32_t>(column.z - columns.front().z), 4);
            hash = hash_bytes(hash, this->hash(column), 8);
        }
        return hash;
    }

    [[nodiscard]] std::uint64_t hash() const {
        return hash(get_occupied_columns());
    }

    [[nodiscard]] bool has_character(CharacterId id) const {
        return column_of_character_.contains(id);
    }

    [[nodiscard]] std::vector<CharacterId> get_characters() const {
        std::vector<CharacterId> ids;
        for (const auto& [id, column] : column_of_character_) {
            if (is_character(id)) {
                ids.push_back(id);
            }
        }
        return ids;
    }

    void reload_ground() {
        shared_.ground_shapes.clear();
        shared_.group_shapes.clear();
        update_surroundings(true);
    }

private:
    // Creates the partition if there is none.
    [[nodiscard]] Partition& open_partition(world::Sector column) {
        std::unique_ptr<Partition>& partition = partitions_[column];
        if (!partition) {
            partition = std::make_unique<Partition>(shared_, column);
        }
        return *partition;
    }

    // Gives a body to each awake object that walks, and to no other object.
    void update_walkers() {
        const std::vector<std::pair<ObjectId, world::Position>> walkers = objects_.find_walkers();
        const auto is_walker = [&](ObjectId id) {
            const auto found = std::ranges::lower_bound(
                walkers, id, {}, [](const auto& each) { return each.first; });
            return found != walkers.end() && found->first == id;
        };
        for (auto each = column_of_character_.begin(); each != column_of_character_.end();) {
            if (!is_character(each->first) && !is_walker(each->first)) {
                partitions_.at(each->second)->remove_character(each->first);
                each = column_of_character_.erase(each);
            } else {
                ++each;
            }
        }
        for (const auto& [id, place] : walkers) {
            if (!column_of_character_.contains(id)) {
                const world::Sector column = get_column(place.sector);
                Partition& partition = open_partition(column);
                partition.add_character(id, world::get_offset(partition.get_origin(), place));
                column_of_character_[id] = column;
            }
        }
    }

    void remove_empty_partitions() {
        std::erase_if(partitions_, [](const auto& each) { return each.second->is_empty(); });
    }

    void update_surroundings(bool force = false) {
        if (shared_.has_sources()) {
            std::set<world::Cell> chunks;
            std::set<std::uint64_t> groups;
            for (const auto& [column, partition] : partitions_) {
                partition->update_surroundings(force);
                for (const world::Cell chunk : partition->get_chunks()) {
                    chunks.insert(chunk);
                }
                for (const std::uint64_t group : partition->get_groups()) {
                    groups.insert(group);
                }
            }
            std::erase_if(shared_.ground_shapes,
                          [&](const auto& each) { return !chunks.contains(each.first); });
            std::erase_if(shared_.group_shapes,
                          [&](const auto& each) { return !groups.contains(each.first); });
        }
        for (const auto& [column, partition] : partitions_) {
            partition->set_solid_boxes(objects_.find_solid_boxes(column));
        }
    }

    SharedShapes shared_;
    Objects objects_;
    std::map<world::Sector, std::unique_ptr<Partition>> partitions_;
    // The body that the current turn asked for.
    std::optional<Partition::CharacterBody> turn_body_;
    std::map<CharacterId, world::Sector> column_of_character_;
    std::uint64_t tick_ = 0;
    std::vector<std::pair<world::Sector, world::Sector>> crossings_;
};

Simulation::Simulation(const std::vector<world::Piece>& pieces, GroundSource ground_source,
                       std::vector<world::Portal> portals, PlacedSource placed_source, Kinds kinds)
    : state_(std::make_unique<State>(pieces, std::move(ground_source), std::move(portals),
                                     std::move(placed_source), std::move(kinds))) {}
Simulation::~Simulation() = default;
Simulation::Simulation(Simulation&&) noexcept = default;
Simulation& Simulation::operator=(Simulation&&) noexcept = default;

void Simulation::restore_objects(const ObjectsState& state) {
    state_->restore_objects(state);
}

void Simulation::set_storage(ColumnStorage& storage) {
    state_->set_storage(storage);
}

void Simulation::load_column(ColumnContents contents) {
    state_->load_column(std::move(contents));
}

std::vector<ColumnContents> Simulation::get_column_contents() const {
    return state_->get_objects().get_column_contents();
}

bool Simulation::send_request(CharacterId id, std::string name, Values values) {
    return state_->send_request(id, std::move(name), std::move(values));
}

void Simulation::send_to_partition(const world::Position& position, std::string name,
                                   Values values) {
    state_->send_to_partition(position, std::move(name), std::move(values));
}

void Simulation::put_object(ObjectId object, const world::Position& position) {
    state_->put_object(object, position);
}

void Simulation::add_character(CharacterId id, const world::Position& position) {
    state_->add_character({.character = make_character(id, position), .held_objects = {}});
}

void Simulation::add_character(CharacterObjects added) {
    state_->add_character(std::move(added));
}

CharacterObjects Simulation::remove_character(CharacterId id) {
    return state_->remove_character(id);
}

void Simulation::set_modes(CharacterId id, std::uint8_t modes) {
    state_->set_modes(id, modes);
}

void Simulation::reload_ground() {
    state_->reload_ground();
}

void Simulation::step(const Inputs& inputs, const Rules& rules) {
    state_->step(inputs, rules);
}

std::uint64_t Simulation::get_tick() const {
    return state_->get_tick();
}

std::vector<CharacterId> Simulation::get_characters() const {
    return state_->get_characters();
}

bool Simulation::has_character(CharacterId id) const {
    return state_->has_character(id);
}

CharacterView Simulation::get_character(CharacterId id) const {
    return state_->get_view(id);
}

std::uint32_t Simulation::count_falls(CharacterId id) const {
    return state_->get_count(id, kFallsName);
}

std::uint32_t Simulation::count_portals_used(CharacterId id) const {
    return state_->get_count(id, kPortalsUsed);
}

std::vector<ObjectInfo> Simulation::get_held_objects(ObjectId holder) const {
    return state_->get_objects().get_held_objects(holder);
}

std::optional<ObjectId> Simulation::find_usable_object(CharacterId id) const {
    const Value* usable = get_value(id, "usable");
    const ObjectRef* object = usable != nullptr ? std::get_if<ObjectRef>(usable) : nullptr;
    return object != nullptr ? std::optional(object->id) : std::nullopt;
}

std::vector<Object> Simulation::copy_held_objects(ObjectId holder) const {
    return state_->get_objects().copy_held_objects(holder);
}

CharacterObjects Simulation::copy_character(CharacterId id) const {
    return state_->get_objects().copy_character(id);
}

std::vector<ObjectInfo> Simulation::get_objects() const {
    return state_->get_objects().get_objects();
}

const Value* Simulation::get_value(ObjectId id, std::string_view name) const {
    return state_->get_objects().get_value(id, name);
}

std::optional<float> Simulation::measure_ground_below(CharacterId id, const world::Position& from,
                                                      float reach) const {
    return state_->get_partition_of(id).measure_ground_below(from, reach);
}

float Simulation::measure_clear_distance(CharacterId id, const world::Position& from,
                                         world::Vec3 offset, float radius) const {
    return state_->get_partition_of(id).measure_clear_distance(from, offset, radius);
}

Snapshot Simulation::save() const {
    return state_->save();
}

bool Simulation::restore(const Snapshot& snapshot) {
    return state_->restore(snapshot);
}

std::uint64_t Simulation::hash() const {
    return state_->hash();
}

std::uint64_t Simulation::hash(world::Sector column) const {
    return state_->hash(column);
}

std::uint64_t Simulation::hash(const std::vector<world::Sector>& columns) const {
    return state_->hash(columns);
}

void Simulation::use_granted_ids() {
    state_->use_granted_ids();
}

void Simulation::grant_ids(world::Sector column, IdRange range) {
    state_->grant_ids(column, range);
}

void Simulation::set_grant_callback(std::function<void(world::Sector, IdRange)> on_grant) {
    state_->set_grant_callback(std::move(on_grant));
}

std::vector<world::Sector> Simulation::get_occupied_columns() const {
    return state_->get_occupied_columns();
}

std::vector<world::Sector> Simulation::find_waking_columns() const {
    return state_->find_waking_columns();
}

ColumnSnapshot Simulation::save_column(world::Sector column) const {
    return state_->save_column(column);
}

void Simulation::restore_column(ColumnSnapshot saved) {
    state_->restore_column(std::move(saved));
}

void Simulation::drop_column(world::Sector column) {
    state_->drop_column(column);
}

const std::vector<Message>& Simulation::get_world_messages() const {
    return state_->get_objects().get_world_messages();
}

std::vector<std::pair<world::Sector, world::Sector>> Simulation::get_crossings() const {
    return state_->get_crossings();
}

} // namespace sim
