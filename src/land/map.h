#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace land {

// The map that the land is made from. Its grids and their units are explained
// in docs/land.md.
struct Map {
    static constexpr std::uint32_t kNone = 0xffffffffU;

    struct Direction {
        std::int32_t east = 0;
        std::int32_t south = 0;
    };
    static constexpr std::array<Direction, 8> kDirections = {
        Direction{.east = 1, .south = 0},  Direction{.east = 1, .south = 1},
        Direction{.east = 0, .south = 1},  Direction{.east = -1, .south = 1},
        Direction{.east = -1, .south = 0}, Direction{.east = -1, .south = -1},
        Direction{.east = 0, .south = -1}, Direction{.east = 1, .south = -1},
    };
    // For squares under the sea.
    static constexpr std::uint8_t kNoDirection = 8;

    enum class ShapedBy : std::uint8_t {
        Water,
        Ice,
        Sediment,
    };

    struct Node {
        std::int32_t x = 0;
        std::int32_t z = 0;
        std::int32_t height = 0;
        // Square kilometres drained, weighted by metres of rain a year.
        std::uint32_t flow = 0;
        std::uint32_t down = kNone;
        std::uint32_t lake = kNone;

        friend constexpr bool operator==(const Node&, const Node&) = default;
    };

    struct Lake {
        std::int32_t x = 0;
        std::int32_t z = 0;
        std::int32_t level = 0;
        std::uint32_t square_count = 0;

        friend constexpr bool operator==(const Lake&, const Lake&) = default;
    };

    std::uint64_t seed = 0;
    // Squares each way: a power of two.
    std::int32_t size = 0;
    std::vector<std::int16_t> heights;
    std::vector<std::uint8_t> down;
    std::vector<std::uint8_t> relief;
    std::vector<ShapedBy> shaped;
    std::vector<std::int16_t> raised;
    std::vector<std::uint8_t> cover;
    std::vector<std::uint8_t> sediment;
    std::vector<std::uint8_t> rain;
    // True metres to a metre of the beds' own scale, in 65,536ths.
    std::uint32_t bed_scale = 65536;
    std::vector<Node> rivers;
    std::vector<Lake> lakes;

    friend bool operator==(const Map&, const Map&) = default;
};

// In cells.
[[nodiscard]] std::int32_t get_square_size(const Map& map);

struct MapPlace {
    std::int32_t x = 0;
    std::int32_t z = 0;

    friend constexpr bool operator==(const MapPlace&, const MapPlace&) = default;
};

// Up to 0.2 of a square off its middle, and it must stay below 0.25 so that
// streams cannot cross. Columns and rows wrap.
[[nodiscard]] MapPlace get_water_place(std::uint64_t seed, std::int32_t across, std::int32_t column,
                                       std::int32_t row);

// Level land with no sea, ridges, beds, rivers or lakes, `height` metres above
// the sea.
[[nodiscard]] Map flatten(Map map, std::int16_t height);

[[nodiscard]] bool save_map(const Map& map, const char* path);
// Nothing if the file cannot be read or is not a map.
[[nodiscard]] std::optional<Map> load_map(const char* path);

// Empty if the map is sound.
[[nodiscard]] std::vector<std::string> find_map_faults(const Map& map);

} // namespace land
