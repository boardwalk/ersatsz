#pragma once

#include "grid.h"

#include <cstdint>
#include <vector>

namespace mapgen {

constexpr std::int32_t kMostPlates = 64;

struct SketchSettings {
    std::uint64_t seed = 1;
    std::int32_t plates = 40;
    // The share of the world that is land, before the sea rises.
    float land = 0.30F;
    // Metres a year where the land rises fastest.
    float uplift = 4.0e-4F;
};

// The world before erosion. It comes from plates of continent or ocean floor
// that collide and pull apart.
struct Sketch {
    // Metres above the sea. Land starts low and almost flat.
    std::vector<float> ground;
    // Metres a year. Negative values sink.
    std::vector<float> uplift;
    // Metres that parts of a continent rise near the end, too late for rivers
    // to cut them up. They become high plains with steep edges.
    std::vector<float> late;
    // The softness of the rock, where 1 is normal.
    std::vector<float> soft;
    // The depth of the beds in the rock, in metres. 0 is old hard rock at the
    // surface.
    std::vector<float> cover;
    // For pictures.
    std::vector<std::uint8_t> plate;
};

[[nodiscard]] Sketch make_sketch(const Grid& grid, const SketchSettings& settings);

} // namespace mapgen
