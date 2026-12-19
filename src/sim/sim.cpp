// See sim.h.

#include "sim/sim.h"

#include "physics/layers.h"

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Geometry/RayAABox.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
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
#include <set>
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

// Puts an id among others, lowest first, if it is not there.
void add_id(std::vector<std::uint64_t>& ids, std::uint64_t id) {
    const auto at = std::ranges::lower_bound(ids, id);
    if (at == ids.end() || *at != id) {
        ids.insert(at, id);
    }
}

bool has_id(const std::vector<std::uint64_t>& ids, std::uint64_t id) {
    return std::ranges::binary_search(ids, id);
}

// How many bodies a partition can hold: the ground, what is placed and the
// doors that are near its characters.
constexpr JPH::uint kMostBodies = 8192;

// The chunks a partition may have ground for: those of its column, and as
// many beyond each side as ground is kept for round a character. Each has
// a slot, counted east and then south from the lowest.
constexpr std::int32_t kSectorChunks = world::kSectorCells / world::kChunkCells;
constexpr std::int32_t kSlotsAcross = kSectorChunks + (2 * kGroundChunks);
constexpr std::uint32_t kSlots = kSlotsAcross * kSlotsAcross;

// The column of sectors a sector is in: the sector with nothing for its
// height.
world::Sector column_of(world::Sector sector) {
    return {sector.x, 0, sector.z};
}

// The chunk whose square of the grid a position is over, with nothing for
// its height.
world::Cell chunk_under(const world::Position& position) {
    const world::Cell chunk = world::chunk_of(world::cell_of(position));
    return {chunk.x, 0, chunk.z};
}

bool same(const world::Position& a, const world::Position& b) {
    return a.sector == b.sector && a.offset == b.offset;
}

bool same(const world::Portal& a, const world::Portal& b) {
    return same(a.at, b.at) && same(a.to, b.to) && a.facing == b.facing && a.turn == b.turn;
}

// Ground as one shape, and the cell it is measured from.
struct MadeGround {
    JPH::Ref<JPH::Shape> shape;
    world::Cell from;
};

// What a piece collides as, with where the piece is at `at`, measured from
// the origin of the shapes. A piece that is turned is the solid its corners
// enclose once they are turned, which is what is drawn of it.
void add_shape(JPH::StaticCompoundShapeSettings& shapes, const world::Piece& piece,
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

// A surface of triangles as one shape that is bumped into from either side,
// with where it is measured from at `at`.
void add_surface(JPH::StaticCompoundShapeSettings& shapes, const world::LandFaces& faces,
                 world::Vec3 at) {
    JPH::TriangleList triangles;
    triangles.reserve(faces.triangles.size());
    for (const std::array<world::Vec3, 3>& triangle : faces.triangles) {
        triangles.emplace_back(to_jolt(triangle[0]), to_jolt(triangle[1]), to_jolt(triangle[2]));
    }
    const JPH::ShapeSettings::ShapeResult mesh = JPH::MeshShapeSettings(triangles).Create();
    if (mesh.HasError()) {
        throw std::runtime_error("a surface of ground cannot be stood on: " +
                                 std::string(std::string_view(mesh.GetError())));
    }
    shapes.AddShape(to_jolt(at), JPH::Quat::sIdentity(), mesh.Get());
}

// The pieces of a group that has been placed, as one shape, and the cell it
// is measured from: the corner of the chunk its first piece is in, as low
// as its lowest piece.
MadeGround make_group(const std::vector<world::Piece>& pieces) {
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

// What every partition of a simulation is made from, which none of them
// changes while it steps: what the world is, what has been done to its
// locks, and the shapes made of it, which are the same wherever they are
// measured from.
struct Shared {
    Shared(const std::vector<world::Piece>& pieces, Ground ground_, Nearby nearby_,
           std::vector<world::Portal> portals_, std::vector<world::Lock> locks_)
        : ground(std::move(ground_)), nearby(std::move(nearby_)), portals(std::move(portals_)),
          locks(std::move(locks_)) {
        // One shape for each chunk of the pieces given at the start.
        for (const auto& [chunk, chunk_pieces] : world::by_chunk(pieces)) {
            JPH::StaticCompoundShapeSettings shapes;
            shapes.SetEmbedded();
            for (const world::Piece& piece : chunk_pieces) {
                add_shape(shapes, piece, world::from_to(world::position_of(chunk), piece.at));
                lowest_still = std::min(lowest_still, world::cell_of(world::bounds(piece).low).y);
            }
            still.push_back({.chunk = chunk, .shape = shapes.Create().Get()});
        }
        character = new JPH::CharacterVirtualSettings;
        // A capsule standing on its end, with the feet at its own origin.
        character->mShape = JPH::RotatedTranslatedShapeSettings(
                                JPH::Vec3(0.0F, kCharacterHalfHeight + kCharacterRadius, 0.0F),
                                JPH::Quat::sIdentity(),
                                new JPH::CapsuleShape(kCharacterHalfHeight, kCharacterRadius))
                                .Create()
                                .Get();
        // Only what touches the rounded bottom of the capsule holds it up.
        character->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -kCharacterRadius);
        // Do not catch on the lines where two pieces of the ground meet.
        character->mEnhancedInternalEdgeRemoval = true;
    }

    // What a character is made from, for the character `id`: the physics
    // engine knows it by that, and so do those that come up against it.
    [[nodiscard]] JPH::Ref<JPH::CharacterVirtualSettings> character_as(CharacterId id) const {
        JPH::Ref<JPH::CharacterVirtualSettings> settings =
            new JPH::CharacterVirtualSettings(*character);
        settings->mID = JPH::CharacterID(id);
        return settings;
    }

    // Whether anything is gathered round the characters as they go.
    [[nodiscard]] bool gathers() const {
        return ground || nearby;
    }

    // The ground of one chunk, as one shape, and the cell it is measured
    // from: the chunk's corner, as low as its lowest piece. Kept once made.
    [[nodiscard]] const MadeGround& ground_of(world::Cell chunk) {
        const auto kept = made.find(chunk);
        if (kept != made.end()) {
            return kept->second;
        }
        return made.emplace(chunk, make_ground(chunk)).first->second;
    }

    [[nodiscard]] MadeGround make_ground(world::Cell chunk) const {
        const ChunkGround chunk_ground = ground(chunk);
        const bool surface = !chunk_ground.faces.triangles.empty();
        if (chunk_ground.pieces.empty() && !surface) {
            return {.shape = nullptr, .from = chunk};
        }
        world::Cell from(chunk.x, std::numeric_limits<std::int32_t>::max(), chunk.z);
        for (const world::Piece& piece : chunk_ground.pieces) {
            from.y = std::min(from.y, world::cell_of(world::bounds(piece).low).y);
        }
        if (surface) {
            from.y = std::min(from.y, chunk_ground.faces.from.y);
        }
        JPH::StaticCompoundShapeSettings shapes;
        shapes.SetEmbedded();
        for (const world::Piece& piece : chunk_ground.pieces) {
            add_shape(shapes, piece, world::from_to(world::position_of(from), piece.at));
        }
        if (surface) {
            add_surface(shapes, chunk_ground.faces,
                        world::from_to(world::position_of(from),
                                       world::position_of(chunk_ground.faces.from)));
        }
        return {.shape = shapes.Create().Get(), .from = from};
    }

    // A group of what has been placed, as one shape. Kept once made.
    [[nodiscard]] const MadeGround& group_of(const Placed::Group& group) {
        const auto kept = groups.find(group.id);
        if (kept != groups.end()) {
            return kept->second;
        }
        return groups.emplace(group.id, make_group(group.pieces)).first->second;
    }

    // The members are in an order that packs them closely. What the physics
    // engine is given to work with for one step, here and at the end.
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    // What makes the ground that is made as wanted, if any is, and what
    // says what has been placed.
    Ground ground;
    Nearby nearby;
    JPH::Ref<JPH::CharacterVirtualSettings> character;
    // The portals and the locks given at the start.
    std::vector<world::Portal> portals;
    std::vector<world::Lock> locks;
    // The locks whose keys have been taken from where they lay, and whose
    // doors have been opened, wherever they are, by their ids, lowest
    // first. They change only between one tick's stepping and the next.
    std::vector<std::uint64_t> taken;
    std::vector<std::uint64_t> opened;
    // The shapes of the pieces given at the start, a chunk at a time.
    struct Still {
        world::Cell chunk;
        JPH::Ref<JPH::Shape> shape;
    };
    std::vector<Still> still;
    // The shapes of the ground that is made as wanted and of the groups
    // placed, for the chunks and the groups that some partition has now.
    std::map<world::Cell, MadeGround> made;
    std::map<std::uint64_t, MadeGround> groups;
    JPH::TempAllocatorImpl temp{kTempAllocatorBytes};
    // How low the lowest of the pieces given at the start is, in cells.
    std::int32_t lowest_still = std::numeric_limits<std::int32_t>::max();
};

// A character: what the physics engine holds of it, in its partition, and
// what its controller remembers.
struct Character {
    CharacterId id = 0;
    JPH::Ref<JPH::CharacterVirtual> body;
    Controller controller;
    // Where a portal has put it this tick, if that is over another column.
    std::optional<world::Position> out;
};

// A character on its way from one partition to another: as it was in the
// one it leaves.
struct Leaving {
    CharacterId id = 0;
    Controller controller;
    std::string body;
    // Where it is: where a portal put it, or its feet.
    world::Position at;
    bool through_portal = false;
    // The column it leaves.
    world::Sector from;
};

// A character as it stands when a tick begins, for the others to come up
// against.
struct Standing {
    CharacterId id = 0;
    world::Position feet;
    world::Vec3 velocity;
};

// What a character comes up against of the other characters: each as it
// stood when the tick began, and never itself. As the physics engine's own
// plain list of characters does it, but for leaving out the character by
// which one it is, not by which object it is.
class Others final : public JPH::CharacterVsCharacterCollision {
public:
    void CollideCharacter(const JPH::CharacterVirtual* character, JPH::RMat44Arg transform,
                          const JPH::CollideShapeSettings& given, JPH::RVec3Arg base,
                          JPH::CollideShapeCollector& collector) const override {
        const JPH::Mat44 here = transform.PostTranslated(-base).ToMat44();
        const JPH::Shape* shape = character->GetShape();
        JPH::CollideShapeSettings settings = given;
        const JPH::AABox bounds = shape->GetWorldSpaceBounds(here, JPH::Vec3::sOne());
        for (const JPH::CharacterVirtual* other : standing) {
            if (other->GetID() == character->GetID() || collector.ShouldEarlyOut()) {
                continue;
            }
            const JPH::Mat44 there =
                other->GetCenterOfMassTransform().PostTranslated(-base).ToMat44();
            // The other's padding is added, to find its outer shell.
            settings.mMaxSeparationDistance =
                given.mMaxSeparationDistance + other->GetCharacterPadding();
            JPH::AABox other_bounds =
                other->GetShape()->GetWorldSpaceBounds(there, JPH::Vec3::sOne());
            other_bounds.ExpandBy(JPH::Vec3::sReplicate(settings.mMaxSeparationDistance));
            if (!bounds.Overlaps(other_bounds)) {
                continue;
            }
            // The collector is told which character this is by its address.
            collector.SetUserData(reinterpret_cast<JPH::uint64>(other)); // NOLINT
            JPH::CollisionDispatch::sCollideShapeVsShape(
                shape, other->GetShape(), JPH::Vec3::sOne(), JPH::Vec3::sOne(), here, there,
                JPH::SubShapeIDCreator(), JPH::SubShapeIDCreator(), settings, collector);
        }
        collector.SetUserData(0);
    }

    void CastCharacter(const JPH::CharacterVirtual* character, JPH::RMat44Arg transform,
                       JPH::Vec3Arg direction, const JPH::ShapeCastSettings& given,
                       JPH::RVec3Arg base, JPH::CastShapeCollector& collector) const override {
        const JPH::Mat44 here = transform.PostTranslated(-base).ToMat44();
        const JPH::ShapeCast cast(character->GetShape(), JPH::Vec3::sOne(), here, direction);
        const JPH::Vec3 middle = cast.mShapeWorldBounds.GetCenter();
        const JPH::Vec3 extent =
            cast.mShapeWorldBounds.GetExtent() + JPH::Vec3::sReplicate(given.mExtraConvexRadius);
        JPH::ShapeCastSettings settings = given;
        for (const JPH::CharacterVirtual* other : standing) {
            if (other->GetID() == character->GetID() || collector.ShouldEarlyOut()) {
                continue;
            }
            const JPH::Mat44 there =
                other->GetCenterOfMassTransform().PostTranslated(-base).ToMat44();
            settings.mExtraConvexRadius = given.mExtraConvexRadius + other->GetCharacterPadding();
            JPH::AABox other_bounds =
                other->GetShape()->GetWorldSpaceBounds(there, JPH::Vec3::sOne());
            other_bounds.ExpandBy(extent + JPH::Vec3::sReplicate(other->GetCharacterPadding()));
            if (!JPH::RayAABoxHits(middle, direction, other_bounds.mMin, other_bounds.mMax)) {
                continue;
            }
            collector.SetUserData(reinterpret_cast<JPH::uint64>(other)); // NOLINT
            JPH::CollisionDispatch::sCastShapeVsShapeWorldSpace(
                cast, settings, other->GetShape(), JPH::Vec3::sOne(), {}, there,
                JPH::SubShapeIDCreator(), JPH::SubShapeIDCreator(), collector);
        }
        collector.SetUserData(0);
    }

    // The others, lowest id first.
    std::vector<const JPH::CharacterVirtual*> standing;
};

// A character is not moved by another it touches: it is stopped by it.
class Unshoved final : public JPH::CharacterContactListener {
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

std::string saved(const JPH::CharacterVirtual& body) {
    JPH::StateRecorderImpl recorder;
    body.SaveState(recorder);
    return recorder.GetData();
}

// One column's part of the simulation: the characters over it, and the
// ground near them, measured from the column's lowest corner at the height
// of the sea.
class Partition {
public:
    Partition(Shared& shared, world::Sector column)
        : shared_(shared), column_(column), origin_(world::position_of(world::first_cell(column))) {
        physics_.Init(kMostBodies, 0, 4096, 4096, broad_phase_layers_, layer_vs_broad_phase_,
                      layer_vs_layer_);
        // One still body for each chunk of the pieces given at the start.
        // The same pieces always give the same bodies with the same IDs.
        std::uint32_t id = 0;
        for (const Shared::Still& still : shared_.still) {
            add_body(still.shape, corner(still.chunk), id);
            id += 1;
        }
        first_made_ = id;
        // The doors come after the ground that may be made round the
        // characters, until anything placed is gathered.
        first_door_ = first_made_ + kSlots;
        shut_doors();
        settle();
    }
    ~Partition() = default;
    Partition(const Partition&) = delete;
    Partition& operator=(const Partition&) = delete;
    Partition(Partition&&) = delete;
    Partition& operator=(Partition&&) = delete;

    [[nodiscard]] const world::Position& origin() const {
        return origin_;
    }
    [[nodiscard]] bool empty() const {
        return characters_.empty();
    }
    [[nodiscard]] const std::vector<Character>& characters() const {
        return characters_;
    }
    // The chunks it has ground for, and the groups placed that it has.
    [[nodiscard]] std::vector<world::Cell> chunks() const {
        std::vector<world::Cell> chunks;
        chunks.reserve(slots_.size());
        for (const std::int32_t slot : slots_) {
            chunks.push_back(chunk_of(slot));
        }
        return chunks;
    }
    [[nodiscard]] const std::vector<std::uint64_t>& groups() const {
        return groups_;
    }

    // Puts a character in with its feet at `feet`, measured from the
    // origin, and nothing else known of it.
    Character& add(CharacterId id, world::Vec3 feet) {
        const auto at = std::ranges::lower_bound(characters_, id, {}, &Character::id);
        Character& character = *characters_.insert(at, Character{});
        character.id = id;
        character.body = new JPH::CharacterVirtual(shared_.character_as(id), to_jolt(feet),
                                                   JPH::Quat::sIdentity(), &physics_);
        character.controller.safe = feet;
        return character;
    }

    // Puts a character in as it was kept. False if the physics engine
    // refuses what was kept of it.
    [[nodiscard]] bool add(const Snapshot::Character& kept) {
        Character& character = add(kept.id, {});
        character.controller = kept.controller;
        return restore(*character.body, kept.body);
    }

    // Takes in a character that has left another partition: by a portal, to
    // where the portal put it; or else as it was, measured from here.
    void arrive(const Leaving& leaving, const world::Position& left) {
        Character& character = add(leaving.id, {});
        character.controller = leaving.controller;
        static_cast<void>(restore(*character.body, leaving.body));
        if (leaving.through_portal) {
            const world::Vec3 at = world::from_to(origin_, leaving.at);
            character.body->SetPosition(to_jolt(at));
            character.controller.safe = at;
        } else {
            // Whole sectors are taken off or put on, which leaves a position
            // as exact as a float can hold it.
            const world::Vec3 shift = world::from_to(origin_, left);
            character.body->SetPosition(character.body->GetPosition() + to_jolt(shift));
            character.controller.safe = character.controller.safe + shift;
        }
    }

    void remove(CharacterId id) {
        std::erase_if(characters_, [&](const Character& each) { return each.id == id; });
    }

    void clear() {
        characters_.clear();
    }

    [[nodiscard]] const Character& character(CharacterId id) const {
        const auto at = std::ranges::lower_bound(characters_, id, {}, &Character::id);
        if (at == characters_.end() || at->id != id) {
            throw std::out_of_range("no such character in the partition");
        }
        return *at;
    }
    [[nodiscard]] Character& character(CharacterId id) {
        return const_cast<Character&>(std::as_const(*this).character(id)); // NOLINT
    }

    [[nodiscard]] CharacterView view(const Character& character) const {
        const bool standing = on_ground(character) && (character.controller.modes & kFlying) == 0;
        return {
            .feet = feet(character),
            .velocity = from_jolt(character.body->GetLinearVelocity()),
            .facing = character.controller.facing,
            .on_ground = standing,
            .ground_up =
                standing ? from_jolt(ground_normal(character)) : world::Vec3(0.0F, 1.0F, 0.0F),
            .modes = character.controller.modes,
        };
    }

    [[nodiscard]] std::optional<float> ground_below(const world::Position& from,
                                                    float reach) const {
        return ground_below(world::from_to(origin_, from), reach);
    }

    // The characters here as they stand, for the others to come up against:
    // not one that is flying, which nothing comes up against.
    void standing(std::vector<Standing>& all) const {
        for (const Character& character : characters_) {
            if ((character.controller.modes & kFlying) != 0) {
                continue;
            }
            all.push_back({
                .id = character.id,
                .feet = feet(character),
                .velocity = from_jolt(character.body->GetLinearVelocity()),
            });
        }
    }

    // Has the characters here come up, this tick, against every character
    // of `all` that is over this column or one next to it, as it stands
    // there, lowest id first; or against none, with no `all`.
    void meet(const std::vector<Standing>* all) {
        others_.standing.clear();
        std::map<CharacterId, JPH::Ref<JPH::CharacterVirtual>> kept;
        for (const Standing& other : all != nullptr ? *all : std::vector<Standing>()) {
            const world::Sector over = other.feet.sector;
            if (std::abs(over.x - column_.x) > 1 || std::abs(over.z - column_.z) > 1) {
                continue;
            }
            const JPH::Vec3 at = to_jolt(world::from_to(origin_, other.feet));
            const auto had = stand_ins_.find(other.id);
            JPH::Ref<JPH::CharacterVirtual> stand_in;
            if (had != stand_ins_.end()) {
                stand_in = had->second;
            } else {
                stand_in = new JPH::CharacterVirtual(shared_.character_as(other.id), at,
                                                     JPH::Quat::sIdentity(), &physics_);
            }
            stand_in->SetPosition(at);
            stand_in->SetLinearVelocity(to_jolt(other.velocity));
            others_.standing.push_back(stand_in.GetPtr());
            kept.emplace(other.id, std::move(stand_in));
        }
        stand_ins_ = std::move(kept);
        for (const Character& character : characters_) {
            character.body->SetCharacterVsCharacterCollision(all != nullptr ? &others_ : nullptr);
            character.body->SetListener(all != nullptr ? &unshoved_ : nullptr);
        }
    }

    // Has a character here take any key it has come to that still lies
    // there, and open any door it has come up to whose key it holds.
    // Whether it opened one: every partition then has to shut its doors
    // again.
    bool use_keys(CharacterId id) {
        if (shared_.locks.empty() && placed_locks_.empty()) {
            return false;
        }
        Character& who = character(id);
        const world::Position at = feet(who);
        Controller& c = who.controller;
        bool any = false;
        each_lock([&](const world::Lock& lock) {
            const world::Vec3 to_key = world::from_to(lock.key, at);
            if (!has_id(shared_.taken, lock.id) && std::abs(to_key.x) < kKeyReach &&
                std::abs(to_key.z) < kKeyReach && to_key.y > -1.0F && to_key.y < 1.5F) {
                add_id(shared_.taken, lock.id);
                add_id(c.keys, lock.id);
            }
            if (!has_id(c.keys, lock.id) || has_id(shared_.opened, lock.id)) {
                return;
            }
            const world::Vec3 in = world::from_to(world::position_of(lock.door.low), at);
            const world::Vec3 size = world::to_metres(lock.door.size);
            if (in.x > -kDoorReach && in.x < size.x + kDoorReach && in.z > -kDoorReach &&
                in.z < size.z + kDoorReach && in.y > -1.0F && in.y < size.y) {
                add_id(shared_.opened, lock.id);
                any = true;
            }
        });
        return any;
    }

    // Makes the doors that are shut be there, and no others. Every door's
    // body is taken away and those that are shut are put back, in the same
    // order and with the same IDs whatever was there before, as the made
    // ground is, so that the physics engine is left the same however it got
    // here. The IDs come after those the ground and what is placed have.
    void shut_doors() {
        remove_bodies(door_bodies_);
        std::uint32_t id = first_door_;
        each_lock([&](const world::Lock& lock) {
            const std::uint32_t body_id = id++;
            if (has_id(shared_.opened, lock.id)) {
                return;
            }
            const world::Box& door = lock.door;
            const JPH::Vec3 half = to_jolt(world::to_metres(door.size) * 0.5F);
            const JPH::Ref<JPH::Shape> shape = new JPH::BoxShape(half);
            door_bodies_.push_back(add_body(shape, corner(door.low) + from_jolt(half), body_id));
        });
        if (!shared_.locks.empty() || !placed_locks_.empty()) {
            physics_.OptimizeBroadPhase();
        }
    }

    // One tick for the characters here, lowest id first.
    void step(const Inputs& inputs) {
        std::vector<world::Vec3> before;
        before.reserve(characters_.size());
        for (Character& character : characters_) {
            before.push_back(from_jolt(character.body->GetPosition()));
            const auto asked = inputs.find(character.id);
            move_character(character, asked == inputs.end() ? Input{} : asked->second);
        }
        physics_.Update(kTickSeconds, 1, &shared_.temp, &shared_.jobs);
        for (std::size_t i = 0; i < characters_.size(); ++i) {
            go_through_portals(characters_[i], before[i]);
        }
    }

    // Takes out the characters that have ended the tick over another
    // column, lowest id first, for the partitions of those columns.
    void leave(std::vector<Leaving>& leaving) {
        for (Character& character : characters_) {
            const world::Position at = character.out.value_or(feet(character));
            if (column_of(at.sector) != column_) {
                leaving.push_back({
                    .id = character.id,
                    .controller = std::move(character.controller),
                    .body = saved(*character.body),
                    .at = at,
                    .through_portal = character.out.has_value(),
                    .from = column_,
                });
                character.body = nullptr;
            }
        }
        std::erase_if(characters_, [](const Character& each) { return each.body == nullptr; });
    }

    // Makes the ground that is made as wanted be that of the chunks round
    // those the characters are in, and no other; and what has been placed,
    // likewise, over the same squares. Nothing is done while the characters
    // stay in the chunks they were in. Otherwise every body of it is taken
    // away and put back, in the same order and with the same IDs whatever
    // was there before, so that the physics engine is left the same however
    // it got here. The doors come after it, and are put back too. `anew`,
    // it is done even where the characters have stayed: what there is to
    // gather has changed.
    void gather(bool anew = false) {
        if (!shared_.gathers()) {
            return;
        }
        // The chunks the characters are in, each once, lowest id first.
        std::vector<world::Cell> rounds;
        for (const Character& character : characters_) {
            const world::Cell round = chunk_under(feet(character));
            if (std::ranges::find(rounds, round) == rounds.end()) {
                rounds.push_back(round);
            }
        }
        std::set<std::int32_t> slots = slots_round(rounds);
        if (slots == slots_ && !anew) {
            return;
        }
        // The doors' bodies come after those gathered, so they go first.
        remove_bodies(door_bodies_);
        remove_bodies(made_bodies_);
        slots_ = std::move(slots);
        lowest_made_ = std::numeric_limits<std::int32_t>::max();
        gather_ground();
        gather_placed(rounds);
        shut_doors();
        settle();
    }

private:
    // The slots of the chunks that ground is kept for round each of some
    // chunks.
    [[nodiscard]] std::set<std::int32_t> slots_round(const std::vector<world::Cell>& rounds) const {
        std::set<std::int32_t> slots;
        for (const world::Cell round : rounds) {
            for (std::int32_t south = -kGroundChunks; south <= kGroundChunks; ++south) {
                for (std::int32_t east = -kGroundChunks; east <= kGroundChunks; ++east) {
                    slots.insert(slot_of(round + world::Cell(east * world::kChunkCells, 0,
                                                             south * world::kChunkCells)));
                }
            }
        }
        return slots;
    }

    // Puts the made ground of every slot there is to have into the physics
    // engine, each with its slot's ID.
    void gather_ground() {
        if (!shared_.ground) {
            return;
        }
        for (const std::int32_t slot : slots_) {
            const MadeGround& ground = shared_.ground_of(chunk_of(slot));
            if (ground.shape != nullptr) {
                lowest_made_ = std::min(lowest_made_, ground.from.y);
                made_bodies_.push_back(add_body(ground.shape, corner(ground.from),
                                                first_made_ + static_cast<std::uint32_t>(slot)));
            }
        }
    }

    // Puts what has been placed over the squares round each of some chunks
    // into the physics engine, each group once, with IDs that come after
    // the made ground's; and takes the portals and the locks there, each
    // once.
    void gather_placed(const std::vector<world::Cell>& rounds) {
        placed_portals_.clear();
        placed_locks_.clear();
        groups_.clear();
        first_door_ = first_made_ + kSlots;
        if (!shared_.nearby) {
            return;
        }
        const world::Cell reach(kGroundChunks * world::kChunkCells, 0,
                                kGroundChunks * world::kChunkCells);
        const world::Cell chunk(world::kChunkCells, 0, world::kChunkCells);
        for (const world::Cell round : rounds) {
            const Placed placed = shared_.nearby(round - reach, round + reach + chunk);
            for (const Placed::Group& group : placed.groups) {
                add_group(group);
            }
            for (const world::Portal& portal : placed.portals) {
                if (std::ranges::none_of(placed_portals_, [&](const world::Portal& each) {
                        return same(each, portal);
                    })) {
                    placed_portals_.push_back(portal);
                }
            }
            for (const world::Lock& lock : placed.locks) {
                if (std::ranges::none_of(placed_locks_, [&](const world::Lock& each) {
                        return each.id == lock.id;
                    })) {
                    placed_locks_.push_back(lock);
                }
            }
        }
    }

    // Puts a group of what has been placed into the physics engine, with
    // the next ID, if it is not there.
    void add_group(const Placed::Group& group) {
        if (std::ranges::find(groups_, group.id) != groups_.end()) {
            return;
        }
        groups_.push_back(group.id);
        const MadeGround& ground = shared_.group_of(group);
        if (ground.shape != nullptr) {
            lowest_made_ = std::min(lowest_made_, ground.from.y);
            made_bodies_.push_back(add_body(ground.shape, corner(ground.from), first_door_));
        }
        first_door_ += 1;
    }

    // A cell's lowest corner, measured from the origin. Exact.
    [[nodiscard]] world::Vec3 corner(world::Cell cell) const {
        return world::from_to(origin_, world::position_of(cell));
    }

    [[nodiscard]] world::Position feet(const Character& character) const {
        return world::moved(origin_, from_jolt(character.body->GetPosition()));
    }

    // The slot of a chunk near the column, and the chunk of a slot.
    [[nodiscard]] std::int32_t slot_of(world::Cell chunk) const {
        const world::Cell off = chunk - world::first_cell(column_);
        return (((off.z / world::kChunkCells) + kGroundChunks) * kSlotsAcross) +
               (off.x / world::kChunkCells) + kGroundChunks;
    }
    [[nodiscard]] world::Cell chunk_of(std::int32_t slot) const {
        const world::Cell first = world::first_cell(column_);
        return {first.x + (((slot % kSlotsAcross) - kGroundChunks) * world::kChunkCells), 0,
                first.z + (((slot / kSlotsAcross) - kGroundChunks) * world::kChunkCells)};
    }

    static bool restore(JPH::CharacterVirtual& body, const std::string& kept) {
        JPH::StateRecorderImpl recorder;
        recorder.WriteBytes(kept.data(), kept.size());
        body.RestoreState(recorder);
        return !recorder.IsFailed();
    }

    // The same as the ground below a position, for a point measured from
    // the origin.
    [[nodiscard]] std::optional<float> ground_below(world::Vec3 from, float reach) const {
        const JPH::RRayCast ray(to_jolt(from), JPH::Vec3(0.0F, -reach, 0.0F));
        JPH::RayCastResult hit;
        if (!physics_.GetNarrowPhaseQuery().CastRay(ray, hit)) {
            return std::nullopt;
        }
        return hit.mFraction * reach;
    }

    // Adds a still body of a shape, with the ID given.
    JPH::BodyID add_body(const JPH::Shape* shape, world::Vec3 at, std::uint32_t id) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        const JPH::BodyCreationSettings settings(shape, to_jolt(at), JPH::Quat::sIdentity(),
                                                 JPH::EMotionType::Static, physics::kLayerStill);
        const JPH::Body* body = bodies.CreateBodyWithID(physics::body_id(id), settings);
        if (body == nullptr) {
            throw std::runtime_error("a partition has more ground than it can hold");
        }
        bodies.AddBody(body->GetID(), JPH::EActivation::DontActivate);
        return body->GetID();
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

    // What has to be done after any of the ground has changed.
    void settle() {
        physics_.OptimizeBroadPhase();
        const std::int32_t lowest = std::min(shared_.lowest_still, lowest_made_);
        if (lowest != std::numeric_limits<std::int32_t>::max()) {
            fall_ends_ = corner({0, lowest, 0}).y - kFallDepth;
        }
    }

    // Every lock there is here: those given at the start, then those placed.
    template <typename Each> void each_lock(const Each& each) const {
        for (const world::Lock& lock : shared_.locks) {
            each(lock);
        }
        for (const world::Lock& lock : placed_locks_) {
            each(lock);
        }
    }

    // Standing on something. The physics engine does not count ground that the
    // character is moving away from, so this is false from the tick of a jump.
    [[nodiscard]] static bool on_ground(const Character& character) {
        return character.body->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    }

    // The speed along the ground to have this tick: nearer to the speed asked
    // for, quickly on the ground and less quickly in the air.
    static Speed run(Character& character, const Input& input, bool grounded) {
        float ask_x = static_cast<float>(input.move_x) / 127.0F;
        float ask_z = static_cast<float>(input.move_z) / 127.0F;
        const float ask = std::sqrt((ask_x * ask_x) + (ask_z * ask_z));
        const bool asking = ask > 0.05F;
        if (asking) {
            character.controller.facing = {ask_x / ask, 0.0F, ask_z / ask};
        }
        if (ask > 1.0F) {
            ask_x /= ask;
            ask_z /= ask;
        }
        float change = grounded ? kGroundBrake : kAirBrake;
        if (asking) {
            change = grounded ? kGroundPickUp : kAirPickUp;
        }
        const JPH::Vec3 velocity = character.body->GetLinearVelocity();
        return approach({.x = velocity.GetX(), .z = velocity.GetZ()},
                        {.x = ask_x * kRunSpeed, .z = ask_z * kRunSpeed}, change * kTickSeconds);
    }

    // Whether a jump starts this tick. A press counts for a few ticks before
    // landing, and the ground for a few ticks after leaving it.
    static bool jump_starts(Controller& c, const Input& input, bool grounded) {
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
    [[nodiscard]] static JPH::Vec3 ground_normal(const Character& character) {
        const JPH::Vec3 normal = character.body->GetGroundNormal();
        // So written that a way up that is not a number is too steep.
        if (normal.GetY() >= character.body->GetCosMaxSlopeAngle()) {
            return normal;
        }
        return JPH::Vec3::sAxisY();
    }

    // The speed to walk at: along the slope of the ground, so that a ramp is
    // run at the same speed as the flat. Ground that can be stood on is never
    // near upright, so its way up always points well up.
    [[nodiscard]] static JPH::Vec3 along_ground(const Character& character, Speed along) {
        const JPH::Vec3 normal = ground_normal(character);
        const float slope =
            -((normal.GetX() * along.x) + (normal.GetZ() * along.z)) / normal.GetY();
        return {along.x, slope, along.z};
    }

    // The speed to go up or down at when not walking. Only a jump goes up:
    // running off the top of a ramp does not launch the character.
    static float rise_in_air(Character& character, bool jump, bool stepped_off) {
        Controller& c = character.controller;
        float rise = character.body->GetLinearVelocity().GetY();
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

    // Puts the character where a portal leads, if its middle went through
    // the doorway of one on the way from where its feet were, `before`, to
    // where they are: as far from where it leads as it was from the doorway,
    // going on as it was, and turned as the portal turns. Where it leads
    // over another column, the character is to be handed to that column's
    // partition, and is put there then.
    void go_through_portals(Character& character, world::Vec3 before) const {
        character.out.reset();
        if (shared_.portals.empty() && placed_portals_.empty()) {
            return;
        }
        const world::Vec3 lift(0.0F, kCharacterHalfHeight + kCharacterRadius, 0.0F);
        const world::Position at = feet(character);
        const world::Position from = world::moved(origin_, before + lift);
        const world::Position to = world::moved(at, lift);
        const world::Portal* gone = nullptr;
        const std::vector<world::Portal>& given = shared_.portals;
        for (const std::vector<world::Portal>* each : {&given, &placed_portals_}) {
            for (const world::Portal& portal : *each) {
                if (gone == nullptr && world::goes_through(portal, from, to)) {
                    gone = &portal;
                }
            }
        }
        if (gone == nullptr) {
            return;
        }
        const world::Position out = world::through(*gone, at);
        const world::Vec3 velocity =
            world::quarter_turned(from_jolt(character.body->GetLinearVelocity()), gone->turn);
        character.body->SetLinearVelocity(to_jolt(velocity));
        Controller& c = character.controller;
        c.facing = world::quarter_turned(c.facing, gone->turn);
        c.portals += 1;
        if (column_of(out.sector) != column_) {
            character.out = out;
            return;
        }
        const world::Vec3 put = world::from_to(origin_, out);
        character.body->SetPosition(to_jolt(put));
        c.safe = put;
    }

    // After a fall out of the world, goes back to where it was last safe to
    // stand. Otherwise remembers this spot if it is one: stood on for a
    // while, with ground under the middle of the feet.
    void recover_or_remember(Character& character, world::Vec3 at) const {
        Controller& c = character.controller;
        if (at.y < fall_ends_) {
            character.body->SetPosition(to_jolt(c.safe));
            character.body->SetLinearVelocity(JPH::Vec3::sZero());
            c.falls += 1;
            c.grounded = 0;
            c.late_jump = 0;
            c.early_jump = 0;
            c.jumping = false;
        } else if (c.grounded >= kSafeTicks &&
                   ground_below(at + world::Vec3(0.0F, 0.25F, 0.0F), 0.75F)) {
            c.safe = at;
        }
    }

    // A tick of flying: where the stick is pushed and up or down as asked,
    // at one speed, through anything. It faces the way it goes.
    static void fly(Character& character, const Input& input) {
        Controller& controller = character.controller;
        float ask_x = static_cast<float>(input.move_x) / 127.0F;
        float ask_z = static_cast<float>(input.move_z) / 127.0F;
        const float ask = std::sqrt((ask_x * ask_x) + (ask_z * ask_z));
        if (ask > 0.05F) {
            controller.facing = {ask_x / ask, 0.0F, ask_z / ask};
        }
        if (ask > 1.0F) {
            ask_x /= ask;
            ask_z /= ask;
        }
        const float up = ((input.buttons & kJump) != 0 ? 1.0F : 0.0F) -
                         ((input.buttons & kDown) != 0 ? 1.0F : 0.0F);
        const JPH::Vec3 speed = JPH::Vec3(ask_x, up, ask_z) * kFlySpeed;
        JPH::CharacterVirtual& body = *character.body;
        body.SetPosition(body.GetPosition() + (speed * kTickSeconds));
        body.SetLinearVelocity(speed);
        controller.buttons = input.buttons;
        controller.jumping = false;
        controller.grounded = 0;
        controller.late_jump = 0;
        controller.early_jump = 0;
    }

    void move_character(Character& character, const Input& input) {
        if ((character.controller.modes & kFlying) != 0) {
            fly(character, input);
            return;
        }
        Controller& controller = character.controller;
        JPH::CharacterVirtual& body = *character.body;
        const bool grounded = on_ground(character);
        // Off the ground since the last tick, and not by jumping.
        const bool stepped_off = !grounded && controller.grounded > 0;
        const Speed along = run(character, input, grounded);
        const bool jump = jump_starts(controller, input, grounded);
        const bool walking = grounded && !jump;

        // The speed to keep, and the speed to move at this tick. Walking, the
        // character is also pressed straight into the ground, which holds it
        // there without sliding it down a slope.
        JPH::Vec3 keep;
        JPH::Vec3 move;
        if (walking) {
            keep = along_ground(character, along);
            move = keep - (ground_normal(character) * (kFallGravity * kTickSeconds));
            controller.jumping = false;
        } else {
            keep = JPH::Vec3(along.x, rise_in_air(character, jump, stepped_off), along.z);
            move = keep;
        }

        const float before = body.GetPosition().GetY();
        const JPH::DefaultBroadPhaseLayerFilter broad_phase =
            physics_.GetDefaultBroadPhaseLayerFilter(physics::kLayerMoving);
        const JPH::DefaultObjectLayerFilter layers =
            physics_.GetDefaultLayerFilter(physics::kLayerMoving);
        const float gravity = keep.GetY() > 0.0F ? kRiseGravity : kFallGravity;
        body.SetLinearVelocity(move);
        JPH::CharacterVirtual::ExtendedUpdateSettings settings;
        settings.mStickToFloorStepDown = JPH::Vec3::sZero(); // done below instead
        settings.mWalkStairsStepUp = JPH::Vec3(0.0F, kStepUp, 0.0F);
        body.ExtendedUpdate(kTickSeconds, JPH::Vec3(0.0F, -gravity, 0.0F), settings, broad_phase,
                            layers, {}, {}, shared_.temp);
        // Running on to a ramp that leads down, the ground falls away under
        // the character. Put it back on ground that is only a little lower,
        // so that it runs down the ramp instead of dropping on to it. The
        // physics engine's own version of this gives up if the character was
        // nudged up at all on the way, which a join between two pieces can do.
        if (walking && !on_ground(character)) {
            body.StickToFloor(JPH::Vec3(0.0F, -kStickDown, 0.0F), broad_phase, layers, {}, {},
                              shared_.temp);
        }
        // The physics engine moves the character but leaves the speed as it
        // was set. If something overhead stopped a jump, stop rising.
        const world::Vec3 at = from_jolt(body.GetPosition());
        if (!walking && keep.GetY() > 1.0F && at.y - before < 0.25F * keep.GetY() * kTickSeconds) {
            keep.SetY(0.0F);
            controller.jumping = false;
        }
        body.SetLinearVelocity(keep);
        recover_or_remember(character, at);
    }

    Shared& shared_;
    world::Sector column_;
    // Where everything is measured from: the lowest corner of the column,
    // at the height of the sea.
    world::Position origin_;
    physics::BroadPhaseLayers broad_phase_layers_;
    physics::LayerVsBroadPhase layer_vs_broad_phase_;
    physics::LayerVsLayer layer_vs_layer_;
    JPH::PhysicsSystem physics_;
    // The characters here, lowest id first. They live in the physics
    // engine, and so come after it.
    std::vector<Character> characters_;
    // What stands in, this tick, for each character there is near, here or
    // next door, as it stood when the tick began; and what has the
    // characters here come up against them.
    std::map<CharacterId, JPH::Ref<JPH::CharacterVirtual>> stand_ins_;
    Others others_;
    Unshoved unshoved_;

    // The ground that is made as wanted: the slots of the chunks there is
    // ground for now, and the bodies of it and of the groups placed.
    std::set<std::int32_t> slots_;
    std::vector<JPH::BodyID> made_bodies_;
    // The groups of what has been placed that are gathered, by their ids,
    // in the order they have their bodies.
    std::vector<std::uint64_t> groups_;
    // How low the lowest piece of the made ground is, in cells.
    std::int32_t lowest_made_ = std::numeric_limits<std::int32_t>::max();
    // The portals and the locks of what has been placed that are gathered.
    std::vector<world::Portal> placed_portals_;
    std::vector<world::Lock> placed_locks_;
    // The IDs of the first body of ground made as wanted and of the first
    // door, and the bodies of the doors that are shut.
    std::uint32_t first_made_ = 0;
    std::uint32_t first_door_ = 0;
    std::vector<JPH::BodyID> door_bodies_;
    // The height, measured from the origin, below which a fall ends.
    float fall_ends_ = -1.0e9F;
};

} // namespace

class Simulation::State {
public:
    State(const std::vector<world::Piece>& pieces, Ground ground,
          std::vector<world::Portal> portals, std::vector<world::Lock> locks, Nearby nearby)
        : shared_(pieces, std::move(ground), std::move(nearby), std::move(portals),
                  std::move(locks)) {}

    void carry(std::vector<std::uint64_t> taken, std::vector<std::uint64_t> opened) {
        std::ranges::sort(taken);
        taken.erase(std::ranges::unique(taken).begin(), taken.end());
        std::ranges::sort(opened);
        opened.erase(std::ranges::unique(opened).begin(), opened.end());
        shared_.taken = std::move(taken);
        shared_.opened = std::move(opened);
        shut_doors();
    }

    void add(CharacterId id, const world::Position& spawn, std::vector<std::uint64_t> keys) {
        if (where_.contains(id)) {
            throw std::invalid_argument("a character is in the simulation already");
        }
        const world::Position at = world::normalized(spawn);
        const world::Sector column = column_of(at.sector);
        Partition& partition = partition_of(column);
        Character& character = partition.add(id, world::from_to(partition.origin(), at));
        std::ranges::sort(keys);
        character.controller.keys = std::move(keys);
        where_[id] = column;
        gather();
    }

    void remove(CharacterId id) {
        const world::Sector column = where_.at(id);
        partitions_.at(column)->remove(id);
        where_.erase(id);
        drop_empty();
        gather();
    }

    void mode(CharacterId id, std::uint8_t modes) {
        partitions_.at(where_.at(id))->character(id).controller.modes = modes;
    }

    void step(const Inputs& inputs, const Rules& rules) {
        // Where every character stands as the tick begins, lowest id first.
        std::vector<Standing> standing;
        if (rules.characters_collide) {
            for (const auto& [column, partition] : partitions_) {
                partition->standing(standing);
            }
            std::ranges::sort(standing, {}, &Standing::id);
        }
        for (const auto& [column, partition] : partitions_) {
            partition->meet(rules.characters_collide ? &standing : nullptr);
        }
        // What the characters do to the locks, lowest id first: so two that
        // come to one key in the same tick always find the same one takes
        // it. A door that is opened is gone from every partition.
        bool opened = false;
        for (const auto& [id, column] : where_) {
            opened = partitions_.at(column)->use_keys(id) || opened;
        }
        if (opened) {
            shut_doors();
        }
        for (const auto& [column, partition] : partitions_) {
            partition->step(inputs);
        }
        // Whatever has ended the tick over another column is handed to that
        // column's partition: in the order of the columns left, and of the
        // characters in each.
        std::vector<Leaving> leaving;
        for (const auto& [column, partition] : partitions_) {
            partition->leave(leaving);
        }
        for (const Leaving& each : leaving) {
            const world::Position left = world::position_of(world::first_cell(each.from));
            const world::Sector column = column_of(each.at.sector);
            partition_of(column).arrive(each, left);
            where_[each.id] = column;
        }
        drop_empty();
        gather();
        tick_ += 1;
    }

    [[nodiscard]] std::uint64_t tick() const {
        return tick_;
    }

    [[nodiscard]] const std::vector<std::uint64_t>& taken() const {
        return shared_.taken;
    }
    [[nodiscard]] const std::vector<std::uint64_t>& opened() const {
        return shared_.opened;
    }

    [[nodiscard]] const Partition& partition_with(CharacterId id) const {
        return *partitions_.at(where_.at(id));
    }

    [[nodiscard]] const Character& character(CharacterId id) const {
        return partition_with(id).character(id);
    }

    [[nodiscard]] Snapshot save() const {
        Snapshot snapshot;
        snapshot.tick = tick_;
        snapshot.taken = shared_.taken;
        snapshot.opened = shared_.opened;
        for (const auto& [column, partition] : partitions_) {
            for (const Character& character : partition->characters()) {
                snapshot.characters.push_back({
                    .id = character.id,
                    .column = column,
                    .controller = character.controller,
                    .body = saved(*character.body),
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
        where_.clear();
        if (snapshot.opened != shared_.opened) {
            shared_.opened = snapshot.opened;
            shut_doors();
        }
        shared_.taken = snapshot.taken;
        bool restored = true;
        for (const Snapshot::Character& character : snapshot.characters) {
            restored = partition_of(character.column).add(character) && restored;
            where_[character.id] = character.column;
        }
        drop_empty();
        gather();
        tick_ = snapshot.tick;
        return restored;
    }

    [[nodiscard]] std::uint64_t hash() const {
        const Snapshot snapshot = save();
        std::uint64_t hash = kFnvOffset;
        hash = hash_bytes(hash, snapshot.tick, 8);
        for (const std::vector<std::uint64_t>* ids : {&snapshot.taken, &snapshot.opened}) {
            hash = hash_bytes(hash, ids->size(), 4);
            for (const std::uint64_t id : *ids) {
                hash = hash_bytes(hash, id, 8);
            }
        }
        for (const Snapshot::Character& character : snapshot.characters) {
            const Controller& controller = character.controller;
            hash = hash_bytes(hash, character.id, 4);
            // Counted from the column the first character is over, like
            // everything else that says where.
            const world::Sector first = snapshot.characters.front().column;
            hash = hash_bytes(hash, static_cast<std::uint32_t>(character.column.x - first.x), 4);
            hash = hash_bytes(hash, static_cast<std::uint32_t>(character.column.z - first.z), 4);
            hash = hash_bytes(hash, controller.modes, 1);
            hash = hash_bytes(hash, controller.buttons, 1);
            hash = hash_bytes(hash, controller.late_jump, 1);
            hash = hash_bytes(hash, controller.early_jump, 1);
            hash = hash_bytes(hash, controller.jumping ? 1 : 0, 1);
            hash = hash_bytes(hash, controller.grounded, 2);
            hash = hash_bytes(hash, controller.falls, 4);
            hash = hash_bytes(hash, controller.portals, 4);
            hash = hash_bytes(hash, controller.keys.size(), 4);
            for (const std::uint64_t id : controller.keys) {
                hash = hash_bytes(hash, id, 8);
            }
            hash = hash_vec3(hash, controller.facing);
            hash = hash_vec3(hash, controller.safe);
            for (const char c : character.body) {
                hash = hash_bytes(hash, static_cast<unsigned char>(c), 1);
            }
        }
        return hash;
    }

    [[nodiscard]] bool has(CharacterId id) const {
        return where_.contains(id);
    }

    [[nodiscard]] std::vector<CharacterId> characters() const {
        std::vector<CharacterId> ids;
        ids.reserve(where_.size());
        for (const auto& [id, column] : where_) {
            ids.push_back(id);
        }
        return ids;
    }

    // What is gathered has changed: the shapes made of it are made again,
    // and every partition gathers again.
    void placed() {
        shared_.made.clear();
        shared_.groups.clear();
        gather(true);
    }

private:
    // The partition of a column, made if there is none.
    [[nodiscard]] Partition& partition_of(world::Sector column) {
        std::unique_ptr<Partition>& partition = partitions_[column];
        if (!partition) {
            partition = std::make_unique<Partition>(shared_, column);
        }
        return *partition;
    }

    // Has every partition have the doors that are shut, and no others.
    void shut_doors() {
        for (const auto& [column, partition] : partitions_) {
            partition->shut_doors();
        }
    }

    // A partition is there only while it has a character in it.
    void drop_empty() {
        std::erase_if(partitions_, [](const auto& each) { return each.second->empty(); });
    }

    // Has every partition gather the ground its characters are near, and
    // keeps the shapes made of the ground only for as long as some
    // partition has them.
    void gather(bool anew = false) {
        if (!shared_.gathers()) {
            return;
        }
        std::set<world::Cell> chunks;
        std::set<std::uint64_t> groups;
        for (const auto& [column, partition] : partitions_) {
            partition->gather(anew);
            for (const world::Cell chunk : partition->chunks()) {
                chunks.insert(chunk);
            }
            for (const std::uint64_t group : partition->groups()) {
                groups.insert(group);
            }
        }
        std::erase_if(shared_.made, [&](const auto& each) { return !chunks.contains(each.first); });
        std::erase_if(shared_.groups,
                      [&](const auto& each) { return !groups.contains(each.first); });
    }

    Shared shared_;
    // The partitions there are, by column, and the column each character
    // is over.
    std::map<world::Sector, std::unique_ptr<Partition>> partitions_;
    std::map<CharacterId, world::Sector> where_;
    std::uint64_t tick_ = 0;
};

Simulation::Simulation(const std::vector<world::Piece>& pieces, Ground ground,
                       std::vector<world::Portal> portals, std::vector<world::Lock> locks,
                       Nearby nearby)
    : state_(std::make_unique<State>(pieces, std::move(ground), std::move(portals),
                                     std::move(locks), std::move(nearby))) {}
Simulation::~Simulation() = default;
Simulation::Simulation(Simulation&&) noexcept = default;
Simulation& Simulation::operator=(Simulation&&) noexcept = default;

void Simulation::carry(std::vector<std::uint64_t> taken, std::vector<std::uint64_t> opened) {
    state_->carry(std::move(taken), std::move(opened));
}

void Simulation::add(CharacterId id, const world::Position& spawn,
                     std::vector<std::uint64_t> keys) {
    state_->add(id, spawn, std::move(keys));
}

void Simulation::remove(CharacterId id) {
    state_->remove(id);
}

void Simulation::mode(CharacterId id, std::uint8_t modes) {
    state_->mode(id, modes);
}

void Simulation::placed() {
    state_->placed();
}

void Simulation::step(const Inputs& inputs, const Rules& rules) {
    state_->step(inputs, rules);
}

std::uint64_t Simulation::tick() const {
    return state_->tick();
}

std::vector<CharacterId> Simulation::characters() const {
    return state_->characters();
}

bool Simulation::has(CharacterId id) const {
    return state_->has(id);
}

CharacterView Simulation::character(CharacterId id) const {
    return state_->partition_with(id).view(state_->character(id));
}

std::uint32_t Simulation::falls(CharacterId id) const {
    return state_->character(id).controller.falls;
}

std::uint32_t Simulation::portals(CharacterId id) const {
    return state_->character(id).controller.portals;
}

const std::vector<std::uint64_t>& Simulation::keys(CharacterId id) const {
    return state_->character(id).controller.keys;
}

const std::vector<std::uint64_t>& Simulation::keys_taken() const {
    return state_->taken();
}

const std::vector<std::uint64_t>& Simulation::doors_opened() const {
    return state_->opened();
}

bool Simulation::holds(CharacterId id, std::uint64_t lock) const {
    return has_id(keys(id), lock);
}

bool Simulation::taken(std::uint64_t lock) const {
    return has_id(keys_taken(), lock);
}

bool Simulation::opened(std::uint64_t lock) const {
    return has_id(doors_opened(), lock);
}

std::optional<float> Simulation::ground_below(CharacterId id, const world::Position& from,
                                              float reach) const {
    return state_->partition_with(id).ground_below(from, reach);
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

} // namespace sim
