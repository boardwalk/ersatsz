#include "grid.h"

#include "land/map.h"

#include <bit>
#include <cmath>

namespace mapgen {

Grid::Grid(std::int32_t across, std::uint64_t seed)
    : across_(across),
      bits_(static_cast<std::uint32_t>(std::countr_zero(static_cast<std::uint32_t>(across)))),
      square_(static_cast<float>(kWorldMetres / across)), seed_(seed) {}

float Grid::get_east(Index square) const {
    const double cells = double{world::kWorldSectors} * world::kSectorCells;
    const land::MapPlace place =
        land::get_water_place(seed_, across_, get_column(square), get_row(square));
    return static_cast<float>((static_cast<double>(place.x) + (cells * 0.5)) * across_ / cells);
}

float Grid::get_south(Index square) const {
    const double cells = double{world::kWorldSectors} * world::kSectorCells;
    const land::MapPlace place =
        land::get_water_place(seed_, across_, get_column(square), get_row(square));
    return static_cast<float>((static_cast<double>(place.z) + (cells * 0.5)) * across_ / cells);
}

float Grid::measure_distance(Index from, Index to) const {
    const auto mask = static_cast<std::uint32_t>(across_ - 1);
    const std::uint32_t half = (mask + 1) / 2;
    const std::int32_t half_way = across_ / 2;
    const auto wrap = [&](std::int32_t squares) {
        const std::uint32_t from_far_side = (static_cast<std::uint32_t>(squares) + half) & mask;
        return static_cast<float>(static_cast<std::int32_t>(from_far_side) - half_way);
    };
    return std::hypot(wrap(get_column(to) - get_column(from)), wrap(get_row(to) - get_row(from))) *
           square_;
}

} // namespace mapgen
