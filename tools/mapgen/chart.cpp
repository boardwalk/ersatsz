#include "chart.h"

#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <vector>

namespace mapgen {

namespace {

constexpr Index kNone = land::Map::kNone;

std::int16_t convert_to_metres(float ground, bool sea) {
    const float rounded = std::clamp(std::round(ground), -32000.0F, 32000.0F);
    // Land stays above 0 and sea does not, since the map has no other way to
    // tell them apart.
    const float kept = sea ? std::min(rounded, 0.0F) : std::max(rounded, 1.0F);
    return static_cast<std::int16_t>(kept);
}

std::int32_t convert_to_steps(float metres) {
    return static_cast<std::int32_t>(std::lround(double{metres} * world::kStepsPerMetre));
}

land::MapPlace get_water_place(const Grid& grid, std::uint64_t seed, Index square) {
    return land::get_water_place(seed, grid.get_size(), grid.get_column(square),
                                 grid.get_row(square));
}

bool is_under_lake(std::span<const float> ground, const Flow& flow, Index square) {
    return flow.sea[square] == 0 && flow.level[square] > ground[square];
}

// Returns the lake that each hollow is part of, or kNone.
std::vector<Index> make_lakes(const Grid& grid, std::span<const float> ground, const Flow& flow,
                              land::Map& map) {
    std::vector<Index> lake_of(flow.bottoms.size(), kNone);
    // The map puts each lake at its deepest square.
    std::vector<Index> deepest;
    for (Index square = 0; square < ground.size(); ++square) {
        if (!is_under_lake(ground, flow, square)) {
            continue;
        }
        const Index first = flow.lake[flow.hollow[square]];
        if (lake_of[first] == kNone) {
            lake_of[first] = static_cast<Index>(map.lakes.size());
            map.lakes.push_back({.level = convert_to_steps(flow.level[square])});
            deepest.push_back(square);
        }
        const Index lake = lake_of[first];
        lake_of[flow.hollow[square]] = lake;
        map.lakes[lake].square_count += 1;
        if (ground[square] < ground[deepest[lake]]) {
            deepest[lake] = square;
        }
    }
    for (std::size_t lake = 0; lake < map.lakes.size(); ++lake) {
        const land::MapPlace place = get_water_place(grid, map.seed, deepest[lake]);
        map.lakes[lake].x = place.x;
        map.lakes[lake].z = place.z;
    }
    return lake_of;
}

std::uint8_t find_direction(const Grid& grid, const Flow& flow, Index square) {
    if (flow.sea[square] != 0) {
        return land::Map::kNoDirection;
    }
    for (std::size_t way = 0; way < land::Map::kDirections.size(); ++way) {
        const land::Map::Direction step = land::Map::kDirections.at(way);
        if (grid.get_neighbour(square, {.east = step.east, .south = step.south}) ==
            flow.to[square]) {
            return static_cast<std::uint8_t>(way);
        }
    }
    return land::Map::kNoDirection;
}

// In tens of metres, from the median height difference to the neighbours. So a
// broad valley has none, even with a mountain on one side.
std::uint8_t compute_relief(const Grid& grid, const land::Map& map, Index square, float steepness) {
    const auto dry = [&](Index at) { return std::max<int>(map.heights[at], 0); };
    if (map.heights[square] <= 0) {
        return 0;
    }
    std::array<int, 8> steps{};
    for (std::size_t way = 0; way < kRound.size(); ++way) {
        steps.at(way) = std::abs(dry(grid.get_neighbour(square, kRound.at(way))) - dry(square));
    }
    std::ranges::sort(steps);
    const float middle = static_cast<float>(steps[3] + steps[4]) * 0.5F;
    return static_cast<std::uint8_t>(std::clamp(std::lround(steepness * middle / 10.0F), 0L, 255L));
}

} // namespace

std::vector<land::Map::ShapedBy> find_shaping(const Grid& grid, std::span<const float> ground,
                                              const Flow& flow, const IceSettings& ice,
                                              std::span<const float> rock, float least_laid) {
    using land::Map;
    std::vector<Map::ShapedBy> shaped(ground.size(), Map::ShapedBy::Water);
    for (Index square = 0; square < ground.size(); ++square) {
        if (flow.sea[square] != 0 || is_under_lake(ground, flow, square) ||
            ground[square] - rock[square] >= least_laid) {
            shaped[square] = Map::ShapedBy::Sediment;
        } else if (get_ice_cover(grid, ice, square, ground[square]) >= 0.5F) {
            shaped[square] = Map::ShapedBy::Ice;
        }
    }
    return shaped;
}

land::Map make_map(const Grid& grid, std::span<const float> ground, const Flow& flow,
                   const MapSettings& charting) {
    const float least_area = charting.least_area;
    land::Map map;
    map.seed = charting.seed;
    map.size = grid.get_size();
    map.heights.reserve(ground.size());
    for (std::size_t square = 0; square < ground.size(); ++square) {
        map.heights.push_back(convert_to_metres(ground[square], flow.sea[square] != 0));
    }
    map.shaped.assign(charting.shaped.begin(), charting.shaped.end());
    map.bed_scale = static_cast<std::uint32_t>(
        std::clamp(std::lround(double{charting.bed_scale} * 65536.0), 1L, 16'777'216L));
    const auto byte = [](float value) {
        return static_cast<std::uint8_t>(std::clamp(std::lround(value), 0L, 255L));
    };
    for (Index square = 0; square < ground.size(); ++square) {
        map.raised.push_back(static_cast<std::int16_t>(
            std::clamp(std::round(charting.top[square]), -32000.0F, 32000.0F)));
        map.cover.push_back(byte(charting.cover[square] / 50.0F));
        map.sediment.push_back(byte(ground[square] - charting.rock[square]));
        map.rain.push_back(byte(charting.rain[square] * 50.0F));
    }
    for (Index square = 0; square < ground.size(); ++square) {
        map.down.push_back(find_direction(grid, flow, square));
        map.relief.push_back(compute_relief(grid, map, square, charting.relief));
    }
    const std::vector<Index> lake_of = make_lakes(grid, ground, flow, map);

    // Water only grows downstream, so the next square is also on the river, or
    // in the sea.
    const auto on_river = [&](Index square) {
        return flow.sea[square] == 0 && flow.area[square] >= least_area;
    };
    std::vector<Index> node_of(ground.size(), kNone);
    for (Index square = 0; square < ground.size(); ++square) {
        if (on_river(square)) {
            node_of[square] = static_cast<Index>(map.rivers.size());
            const double flowing = std::min(double{flow.area[square]} / 1.0e6, 4.0e9);
            const land::MapPlace place = get_water_place(grid, map.seed, square);
            map.rivers.push_back({
                .x = place.x,
                .z = place.z,
                .height = convert_to_steps(flow.level[square]),
                .flow = static_cast<std::uint32_t>(flowing),
                .down = kNone,
                .lake = is_under_lake(ground, flow, square) ? lake_of[flow.hollow[square]] : kNone,
            });
        }
    }
    for (Index square = 0; square < ground.size(); ++square) {
        if (node_of[square] != kNone) {
            map.rivers[node_of[square]].down = node_of[flow.to[square]];
        }
    }
    return map;
}

} // namespace mapgen
