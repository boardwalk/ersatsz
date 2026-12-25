#pragma once

#include "sim/sim.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cstdint>
#include <set>
#include <vector>

// Numbers the chunks that a partition may have ground for: those of its column,
// and kGroundChunks more on every side.
namespace sim {

inline constexpr std::int32_t kSlotsAcross =
    (world::kSectorCells / world::kChunkCells) + (2 * kGroundChunks);
inline constexpr std::uint32_t kSlots = kSlotsAcross * kSlotsAcross;

// Chunks each way around an object with kNeedsGround, so a test of its way can go
// 16 m from it.
inline constexpr std::int32_t kObjectGroundChunks = 1;

// Returns the chunk that a position is in, at height zero.
[[nodiscard]] world::Cell get_ground_chunk(const world::Position& position);

// Needs ground in this many chunks each way around a chunk.
struct GroundCenter {
    world::Cell chunk;
    std::int32_t reach = 0;

    bool operator==(const GroundCenter&) const = default;
};

[[nodiscard]] std::set<std::int32_t> find_slots(world::Sector column,
                                                const std::vector<GroundCenter>& centers);

[[nodiscard]] world::Cell get_chunk_in_slot(world::Sector column, std::int32_t slot);

} // namespace sim
