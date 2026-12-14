#include "mapgen/grid.h"

#include "world/map.h"

#include <bit>
#include <cmath>

namespace mapgen {

Grid::Grid(std::int32_t across, std::uint64_t seed)
    : across_(across),
      bits_(static_cast<std::uint32_t>(std::countr_zero(static_cast<std::uint32_t>(across)))),
      square_(static_cast<float>(kWorldMetres / across)), seed_(seed) {}

float Grid::east(Index square) const {
    const double cells = double{world::kWorldSectors} * world::kSectorCells;
    const world::MapPlace place = world::water_place(seed_, across_, column(square), row(square));
    return static_cast<float>((static_cast<double>(place.x) + (cells * 0.5)) * across_ / cells);
}

float Grid::south(Index square) const {
    const double cells = double{world::kWorldSectors} * world::kSectorCells;
    const world::MapPlace place = world::water_place(seed_, across_, column(square), row(square));
    return static_cast<float>((static_cast<double>(place.z) + (cells * 0.5)) * across_ / cells);
}

float Grid::apart(Index from, Index to) const {
    const auto mask = static_cast<std::uint32_t>(across_ - 1);
    const std::uint32_t half = (mask + 1) / 2;
    const std::int32_t half_way = across_ / 2;
    const auto short_way = [&](std::int32_t squares) {
        const std::uint32_t from_far_side = (static_cast<std::uint32_t>(squares) + half) & mask;
        return static_cast<float>(static_cast<std::int32_t>(from_far_side) - half_way);
    };
    return std::hypot(short_way(column(to) - column(from)), short_way(row(to) - row(from))) *
           square_;
}

} // namespace mapgen
