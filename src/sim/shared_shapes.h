#pragma once

#include "sim/capsule.h"
#include "sim/sim.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/PhysicsSettings.h>

#include "work/work.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace sim {

// Scratch memory for the physics engine.
constexpr std::size_t kTempAllocatorBytes = std::size_t{4} << 20U;

// The shape is measured from `corner`.
struct GroundShape {
    JPH::Ref<JPH::Shape> shape;
    world::Cell corner;
};

// Scratch memory and a job runner for the physics engine. Each thread has its own.
struct Scratch {
    JPH::TempAllocatorImpl temp_allocator{kTempAllocatorBytes};
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
};

// Everything that partitions share. Apart from the scratch memory, it does not change
// while they step.
struct SharedShapes {
    SharedShapes(const std::vector<world::Piece>& pieces, GroundSource ground_,
                 PlacedSource nearby_);

    [[nodiscard]] JPH::Ref<JPH::CharacterVirtualSettings>
    make_character_settings(ObjectId id) const;

    // For others to collide with. Upright without a capsule.
    [[nodiscard]] JPH::Ref<JPH::CharacterVirtualSettings>
    make_character_settings(ObjectId id, const std::optional<Capsule>& capsule) const;

    [[nodiscard]] bool has_sources() const {
        return ground_source || placed_source;
    }

    [[nodiscard]] GroundShape make_ground(world::Cell chunk) const;

    // A partition calls `use_` for each shape that it gives a body, and `release_`
    // when it removes the body. A shape that is not there yet is made.
    [[nodiscard]] const GroundShape& use_ground(world::Cell chunk);
    void release_ground(world::Cell chunk);
    [[nodiscard]] const GroundShape& use_group(const PlacedPieces::Group& group);
    void release_group(std::uint64_t id);
    // Adds a shape that a partition is about to use.
    void add_ground(world::Cell chunk, GroundShape shape);
    // Forgets the released shapes that no partition uses. So the cost does not grow
    // with the world.
    void drop_unused();

    // Returns the scratch memory of the calling thread, which is made when first needed.
    [[nodiscard]] Scratch& get_scratch() {
        std::unique_ptr<Scratch>& scratch = scratches.at(work::get_lane());
        if (!scratch) {
            scratch = std::make_unique<Scratch>();
        }
        return *scratch;
    }

    float tick_seconds = 0.0F;
    GroundSource ground_source;
    PlacedSource placed_source;
    JPH::Ref<JPH::CharacterVirtualSettings> character_settings;
    struct StartChunk {
        world::Cell chunk;
        JPH::Ref<JPH::Shape> shape;
    };
    std::vector<StartChunk> start_chunks;
    struct UsedShape {
        GroundShape shape;
        std::uint32_t users = 0;
    };
    std::map<world::Cell, UsedShape> ground_shapes;
    std::map<std::uint64_t, UsedShape> group_shapes;
    // Those to look at in drop_unused.
    std::vector<world::Cell> released_chunks;
    std::vector<std::uint64_t> released_groups;
    std::array<std::unique_ptr<Scratch>, work::kMaxLanes> scratches;
    std::int32_t lowest_start_cell = std::numeric_limits<std::int32_t>::max();
};

} // namespace sim
