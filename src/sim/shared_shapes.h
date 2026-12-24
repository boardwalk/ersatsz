#pragma once

#include "sim/sim.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/PhysicsSettings.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <vector>

namespace sim {

// Scratch memory for the physics engine.
constexpr std::size_t kTempAllocatorBytes = std::size_t{4} << 20U;

// The shape is measured from `corner`.
struct GroundShape {
    JPH::Ref<JPH::Shape> shape;
    world::Cell corner;
};

// Everything that partitions share. It does not change while they step.
struct SharedShapes {
    SharedShapes(const std::vector<world::Piece>& pieces, GroundSource ground_,
                 PlacedSource nearby_, std::vector<world::Portal> portals_);

    [[nodiscard]] JPH::Ref<JPH::CharacterVirtualSettings>
    make_character_settings(CharacterId id) const;

    [[nodiscard]] bool has_sources() const {
        return ground_source || placed_source;
    }

    [[nodiscard]] const GroundShape& get_ground(world::Cell chunk);

    [[nodiscard]] GroundShape make_ground(world::Cell chunk) const;

    [[nodiscard]] const GroundShape& get_group(const PlacedPieces::Group& group);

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

} // namespace sim
