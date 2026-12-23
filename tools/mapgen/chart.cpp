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

std::int16_t whole_metres(float ground, bool sea) {
    const float rounded = std::clamp(std::round(ground), -32000.0F, 32000.0F);
    // Land stays land and sea stays sea, however near the line. The floor of
    // a lake that is below the sea is put just above it, since on the map
    // anything lower is sea: such a lake comes out shallower than it is.
    const float kept = sea ? std::min(rounded, 0.0F) : std::max(rounded, 1.0F);
    return static_cast<std::int16_t>(kept);
}

std::int32_t steps(float metres) {
    return static_cast<std::int32_t>(std::lround(double{metres} * world::kStepsPerMetre));
}

// Where the water of a square is.
land::MapPlace place_of(const Grid& grid, std::uint64_t seed, Index square) {
    return land::get_water_place(seed, grid.across(), grid.column(square), grid.row(square));
}

bool under_lake(std::span<const float> ground, const Flow& flow, Index square) {
    return flow.sea[square] == 0 && flow.level[square] > ground[square];
}

// The lakes, and which lake each hollow is part of, if it holds water.
std::vector<Index> chart_lakes(const Grid& grid, std::span<const float> ground, const Flow& flow,
                               land::Map& map) {
    std::vector<Index> lake_of(flow.bottoms.size(), kNone);
    // The deepest square found so far under each lake: that is where the
    // lake is said to be.
    std::vector<Index> deepest;
    for (Index square = 0; square < ground.size(); ++square) {
        if (!under_lake(ground, flow, square)) {
            continue;
        }
        // Hollows that share their water are one lake, kept under the number
        // of the hollow that stands for them all.
        const Index first = flow.lake[flow.hollow[square]];
        if (lake_of[first] == kNone) {
            lake_of[first] = static_cast<Index>(map.lakes.size());
            map.lakes.push_back({.level = steps(flow.level[square])});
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
        const land::MapPlace place = place_of(grid, map.seed, deepest[lake]);
        map.lakes[lake].x = place.x;
        map.lakes[lake].z = place.z;
    }
    return lake_of;
}

// Which of the ways water can go leads from a square to the one its water
// goes to.
std::uint8_t way_of(const Grid& grid, const Flow& flow, Index square) {
    if (flow.sea[square] != 0) {
        return land::Map::kNoDirection;
    }
    for (std::size_t way = 0; way < land::Map::kDirections.size(); ++way) {
        const land::Map::Direction step = land::Map::kDirections.at(way);
        if (grid.beside(square, {.east = step.east, .south = step.south}) == flow.to[square]) {
            return static_cast<std::uint8_t>(way);
        }
    }
    return land::Map::kNoDirection;
}

// How high the ridges of a square stand over its water, in tens of metres:
// from how far the squares round it stand above or below it, taking the
// middle of the eight. A square in a broad level valley has most of them
// level with it, and has none; one on a slope or among peaks has a good
// deal.
std::uint8_t relief_of(const Grid& grid, const land::Map& map, Index square, float steepness) {
    const auto dry = [&](Index at) { return std::max<int>(map.heights[at], 0); };
    if (map.heights[square] <= 0) {
        return 0;
    }
    std::array<int, 8> steps{};
    for (std::size_t way = 0; way < kRound.size(); ++way) {
        steps.at(way) = std::abs(dry(grid.beside(square, kRound.at(way))) - dry(square));
    }
    std::ranges::sort(steps);
    const float middle = static_cast<float>(steps[3] + steps[4]) * 0.5F;
    return static_cast<std::uint8_t>(std::clamp(std::lround(steepness * middle / 10.0F), 0L, 255L));
}

} // namespace

std::vector<land::Map::ShapedBy> shaped_by(const Grid& grid, std::span<const float> ground,
                                           const Flow& flow, const IceSettings& ice,
                                           std::span<const float> rock, float least_laid) {
    using land::Map;
    std::vector<Map::ShapedBy> shaped(ground.size(), Map::ShapedBy::Water);
    for (Index square = 0; square < ground.size(); ++square) {
        if (flow.sea[square] != 0 || under_lake(ground, flow, square) ||
            ground[square] - rock[square] >= least_laid) {
            shaped[square] = Map::ShapedBy::Sediment;
        } else if (ice_cover(grid, ice, square, ground[square]) >= 0.5F) {
            shaped[square] = Map::ShapedBy::Ice;
        }
    }
    return shaped;
}

land::Map chart(const Grid& grid, std::span<const float> ground, const Flow& flow,
                const Charting& charting) {
    const float least_area = charting.least_area;
    land::Map map;
    map.seed = charting.seed;
    map.size = grid.across();
    map.heights.reserve(ground.size());
    for (std::size_t square = 0; square < ground.size(); ++square) {
        map.heights.push_back(whole_metres(ground[square], flow.sea[square] != 0));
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
        map.down.push_back(way_of(grid, flow, square));
        map.relief.push_back(relief_of(grid, map, square, charting.relief));
    }
    const std::vector<Index> lake_of = chart_lakes(grid, ground, flow, map);

    // A river only gathers water as it goes, so whatever a square on a river
    // runs to is on the river too, unless it is the sea.
    const auto on_river = [&](Index square) {
        return flow.sea[square] == 0 && flow.area[square] >= least_area;
    };
    std::vector<Index> node_of(ground.size(), kNone);
    for (Index square = 0; square < ground.size(); ++square) {
        if (on_river(square)) {
            node_of[square] = static_cast<Index>(map.rivers.size());
            const double flowing = std::min(double{flow.area[square]} / 1.0e6, 4.0e9);
            const land::MapPlace place = place_of(grid, map.seed, square);
            map.rivers.push_back({
                .x = place.x,
                .z = place.z,
                .height = steps(flow.level[square]),
                .flow = static_cast<std::uint32_t>(flowing),
                .down = kNone,
                .lake = under_lake(ground, flow, square) ? lake_of[flow.hollow[square]] : kNone,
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
