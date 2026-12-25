#include "sim/ground_slots.h"

namespace sim {

namespace {

std::int32_t get_slot(world::Sector column, world::Cell chunk) {
    const world::Cell offset = chunk - world::get_first_cell(column);
    return (((offset.z / world::kChunkCells) + kGroundChunks) * kSlotsAcross) +
           (offset.x / world::kChunkCells) + kGroundChunks;
}

} // namespace

world::Cell get_ground_chunk(const world::Position& position) {
    const world::Cell chunk = world::get_chunk(world::get_cell(position));
    return {chunk.x, 0, chunk.z};
}

std::set<std::int32_t> find_slots(world::Sector column, const std::vector<GroundCenter>& centers) {
    std::set<std::int32_t> slots;
    for (const auto& [chunk, reach] : centers) {
        for (std::int32_t south = -reach; south <= reach; ++south) {
            for (std::int32_t east = -reach; east <= reach; ++east) {
                slots.insert(get_slot(column, chunk + world::Cell(east * world::kChunkCells, 0,
                                                                  south * world::kChunkCells)));
            }
        }
    }
    return slots;
}

world::Cell get_chunk_in_slot(world::Sector column, std::int32_t slot) {
    const world::Cell first = world::get_first_cell(column);
    return {first.x + (((slot % kSlotsAcross) - kGroundChunks) * world::kChunkCells), 0,
            first.z + (((slot / kSlotsAcross) - kGroundChunks) * world::kChunkCells)};
}

} // namespace sim
