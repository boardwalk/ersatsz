#include "mapgen/chart.h"

#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace mapgen {

namespace {

constexpr Index kNone = world::Map::kNone;
constexpr double kWorldCells = double{world::kWorldSectors} * world::kSectorCells;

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

// How far a place is from the middle of the world, in cells, from how far it
// is from the grid's north-west corner in squares.
std::int32_t cells(const Grid& grid, float squares) {
    const double across = kWorldCells / grid.across();
    const double from_middle = (double{squares} * across) - (kWorldCells * 0.5);
    return static_cast<std::int32_t>(
        std::clamp(std::floor(from_middle), -kWorldCells * 0.5, (kWorldCells * 0.5) - 1.0));
}

bool under_lake(std::span<const float> ground, const Flow& flow, Index square) {
    return flow.sea[square] == 0 && flow.level[square] > ground[square];
}

// The lakes, and which lake each hollow is part of, if it holds water.
std::vector<Index> chart_lakes(const Grid& grid, std::span<const float> ground, const Flow& flow,
                               world::Map& map) {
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
        map.lakes[lake].squares += 1;
        if (ground[square] < ground[deepest[lake]]) {
            deepest[lake] = square;
        }
    }
    for (std::size_t lake = 0; lake < map.lakes.size(); ++lake) {
        map.lakes[lake].x = cells(grid, grid.east(deepest[lake]));
        map.lakes[lake].z = cells(grid, grid.south(deepest[lake]));
    }
    return lake_of;
}

} // namespace

world::Map chart(const Grid& grid, std::span<const float> ground, const Flow& flow,
                 std::uint64_t seed, float least_area) {
    world::Map map;
    map.seed = seed;
    map.across = grid.across();
    map.heights.reserve(ground.size());
    for (std::size_t square = 0; square < ground.size(); ++square) {
        map.heights.push_back(whole_metres(ground[square], flow.sea[square] != 0));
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
            map.rivers.push_back({
                .x = cells(grid, grid.east(square)),
                .z = cells(grid, grid.south(square)),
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
