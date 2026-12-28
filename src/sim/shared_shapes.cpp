#include "sim/shared_shapes.h"

#include "sim/capsule.h"
#include "sim/convert.h"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace sim {

namespace {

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

} // namespace

SharedShapes::SharedShapes(const std::vector<world::Piece>& pieces, GroundSource ground_,
                           PlacedSource nearby_)
    : ground_source(std::move(ground_)), placed_source(std::move(nearby_)) {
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
            JPH::Vec3(0.0F, kCharacterHalfHeight + kCharacterRadius, 0.0F), JPH::Quat::sIdentity(),
            new JPH::CapsuleShape(kCharacterHalfHeight, kCharacterRadius))
            .Create()
            .Get();
    // Only contacts with the rounded bottom hold it up.
    character_settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -kCharacterRadius);
    // Jolt's sweep ignores this, so with it on the character can stop dead
    // where two slopes join.
    character_settings->mEnhancedInternalEdgeRemoval = false;
}

JPH::Ref<JPH::CharacterVirtualSettings> SharedShapes::make_character_settings(ObjectId id) const {
    JPH::Ref<JPH::CharacterVirtualSettings> settings =
        new JPH::CharacterVirtualSettings(*character_settings);
    // Jolt's ids have 32 bits. Objects use the upper half, and players the
    // lower.
    const std::uint64_t folded = (id.value ^ (id.value >> 32U)) * 0x9E3779B1U;
    settings->mID = JPH::CharacterID(
        !is_character(id) ? 0x80000000U | static_cast<std::uint32_t>((folded >> 16U) & 0x7FFFFFFFU)
                          : static_cast<std::uint32_t>(id.value));
    return settings;
}

JPH::Ref<JPH::CharacterVirtualSettings>
SharedShapes::make_character_settings(ObjectId id, const std::optional<Capsule>& capsule) const {
    JPH::Ref<JPH::CharacterVirtualSettings> settings = make_character_settings(id);
    if (capsule) {
        const CapsuleShape made = make_capsule_shape(*capsule);
        settings->mShape =
            JPH::RotatedTranslatedShapeSettings(made.middle, made.turn, made.shape).Create().Get();
    }
    return settings;
}

const GroundShape& SharedShapes::use_ground(world::Cell chunk) {
    auto found = ground_shapes.find(chunk);
    if (found == ground_shapes.end()) {
        found = ground_shapes.emplace(chunk, UsedShape{.shape = make_ground(chunk)}).first;
    }
    found->second.users += 1;
    return found->second.shape;
}

void SharedShapes::release_ground(world::Cell chunk) {
    if (const auto found = ground_shapes.find(chunk); found != ground_shapes.end()) {
        found->second.users -= 1;
        released_chunks.push_back(chunk);
    }
}

void SharedShapes::add_ground(world::Cell chunk, GroundShape shape) {
    ground_shapes.emplace(chunk, UsedShape{.shape = std::move(shape)});
    released_chunks.push_back(chunk);
}

void SharedShapes::drop_unused() {
    for (const world::Cell chunk : std::exchange(released_chunks, {})) {
        if (const auto found = ground_shapes.find(chunk);
            found != ground_shapes.end() && found->second.users == 0) {
            ground_shapes.erase(found);
        }
    }
    for (const std::uint64_t id : std::exchange(released_groups, {})) {
        if (const auto found = group_shapes.find(id);
            found != group_shapes.end() && found->second.users == 0) {
            group_shapes.erase(found);
        }
    }
}

GroundShape SharedShapes::make_ground(world::Cell chunk) const {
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

const GroundShape& SharedShapes::use_group(const PlacedPieces::Group& group) {
    auto found = group_shapes.find(group.id);
    if (found == group_shapes.end()) {
        found = group_shapes.emplace(group.id, UsedShape{.shape = make_group(group.pieces)}).first;
    }
    found->second.users += 1;
    return found->second.shape;
}

void SharedShapes::release_group(std::uint64_t id) {
    if (const auto found = group_shapes.find(id); found != group_shapes.end()) {
        found->second.users -= 1;
        released_groups.push_back(id);
    }
}

} // namespace sim
