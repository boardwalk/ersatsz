#include "land/map.h"

#include "chance/chance.h"
#include "files/files.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ios>
#include <span>
#include <string_view>
#include <unordered_map>

namespace land {

namespace {

constexpr std::int64_t kWorldCells = std::int64_t{world::kWorldSectors} * world::kSectorCells;

constexpr std::array<char, 8> kMagic = {'E', 'R', 'S', 'A', 'T', 'S', 'Z', 'M'};
constexpr std::uint32_t kVersion = 3;
constexpr std::size_t kNameSize = 8;
constexpr std::size_t kNodeSize = 24;
constexpr std::size_t kLakeSize = 16;

// Lowest byte first.
void append_number(std::vector<std::uint8_t>& out, std::uint64_t value, std::size_t bytes) {
    for (std::size_t byte = 0; byte < bytes; ++byte) {
        out.push_back(static_cast<std::uint8_t>(value >> (8U * byte)));
    }
}

void append_signed(std::vector<std::uint8_t>& out, std::int32_t value) {
    append_number(out, static_cast<std::uint32_t>(value), 4);
}

void append_name(std::vector<std::uint8_t>& out, std::string_view name) {
    for (std::size_t letter = 0; letter < kNameSize; ++letter) {
        out.push_back(letter < name.size() ? static_cast<std::uint8_t>(name[letter]) : 0);
    }
}

struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t at = 0;
    bool is_truncated = false;

    std::uint64_t read(std::size_t count) {
        if (bytes.size() - at < count) {
            is_truncated = true;
            at = bytes.size();
            return 0;
        }
        std::uint64_t value = 0;
        for (std::size_t byte = 0; byte < count; ++byte) {
            value |= std::uint64_t{bytes[at + byte]} << (8U * byte);
        }
        at += count;
        return value;
    }
    std::uint32_t read_u32() {
        return static_cast<std::uint32_t>(read(4));
    }
    std::int32_t read_i32() {
        return static_cast<std::int32_t>(read_u32());
    }
};

std::vector<std::uint8_t> make_heights_section(const std::vector<std::int16_t>& heights) {
    std::vector<std::uint8_t> out;
    out.reserve(heights.size() * 2);
    for (const std::int16_t height : heights) {
        append_number(out, static_cast<std::uint16_t>(height), 2);
    }
    return out;
}

std::vector<std::uint8_t> make_rivers_section(const Map& map) {
    std::vector<std::uint8_t> out;
    out.reserve(map.rivers.size() * kNodeSize);
    for (const Map::Node& node : map.rivers) {
        append_signed(out, node.x);
        append_signed(out, node.z);
        append_signed(out, node.height);
        append_number(out, node.flow, 4);
        append_number(out, node.down, 4);
        append_number(out, node.lake, 4);
    }
    return out;
}

std::vector<std::uint8_t> make_lakes_section(const Map& map) {
    std::vector<std::uint8_t> out;
    out.reserve(map.lakes.size() * kLakeSize);
    for (const Map::Lake& lake : map.lakes) {
        append_signed(out, lake.x);
        append_signed(out, lake.z);
        append_signed(out, lake.level);
        append_number(out, lake.square_count, 4);
    }
    return out;
}

template <typename Each>
std::vector<std::uint8_t> make_bytes_section(const std::vector<Each>& grid) {
    std::vector<std::uint8_t> out;
    out.reserve(grid.size());
    for (const Each each : grid) {
        out.push_back(static_cast<std::uint8_t>(each));
    }
    return out;
}

// Copied whole, since there are millions of squares and a map is read at every
// start.
template <typename Each>
bool read_bytes(std::span<const std::uint8_t> bytes, std::vector<Each>& grid) {
    static_assert(sizeof(Each) == 1);
    grid.resize(bytes.size());
    if (!bytes.empty()) {
        std::memcpy(grid.data(), bytes.data(), bytes.size());
    }
    return true;
}

bool read_heights(std::span<const std::uint8_t> bytes, std::vector<std::int16_t>& heights) {
    if (bytes.size() % 2 != 0) {
        return false;
    }
    heights.resize(bytes.size() / 2);
    if (std::endian::native == std::endian::little) {
        if (!bytes.empty()) {
            std::memcpy(heights.data(), bytes.data(), bytes.size());
        }
        return true;
    }
    for (std::size_t height = 0; height < heights.size(); ++height) {
        const auto low = static_cast<unsigned>(bytes[2 * height]);
        const auto high = static_cast<unsigned>(bytes[(2 * height) + 1]);
        heights[height] = static_cast<std::int16_t>(static_cast<std::uint16_t>(low | (high << 8U)));
    }
    return true;
}

bool read_rivers(std::span<const std::uint8_t> bytes, Map& map) {
    if (bytes.size() % kNodeSize != 0) {
        return false;
    }
    Reader reader{.bytes = bytes};
    map.rivers.reserve(bytes.size() / kNodeSize);
    while (reader.at < bytes.size()) {
        Map::Node node;
        node.x = reader.read_i32();
        node.z = reader.read_i32();
        node.height = reader.read_i32();
        node.flow = reader.read_u32();
        node.down = reader.read_u32();
        node.lake = reader.read_u32();
        map.rivers.push_back(node);
    }
    return true;
}

bool read_lakes(std::span<const std::uint8_t> bytes, Map& map) {
    if (bytes.size() % kLakeSize != 0) {
        return false;
    }
    Reader reader{.bytes = bytes};
    map.lakes.reserve(bytes.size() / kLakeSize);
    while (reader.at < bytes.size()) {
        Map::Lake lake;
        lake.x = reader.read_i32();
        lake.z = reader.read_i32();
        lake.level = reader.read_i32();
        lake.square_count = reader.read_u32();
        map.lakes.push_back(lake);
    }
    return true;
}

// Skips a section it does not know.
bool read_section(std::string_view name, std::span<const std::uint8_t> bytes, Map& map) {
    if (name == "heights") {
        return read_heights(bytes, map.heights);
    }
    if (name == "rivers") {
        return read_rivers(bytes, map);
    }
    if (name == "lakes") {
        return read_lakes(bytes, map);
    }
    if (name == "down") {
        return read_bytes(bytes, map.down);
    }
    if (name == "relief") {
        return read_bytes(bytes, map.relief);
    }
    if (name == "shaped") {
        return read_bytes(bytes, map.shaped);
    }
    if (name == "raised") {
        return read_heights(bytes, map.raised);
    }
    if (name == "cover") {
        return read_bytes(bytes, map.cover);
    }
    if (name == "sediment") {
        return read_bytes(bytes, map.sediment);
    }
    if (name == "rain") {
        return read_bytes(bytes, map.rain);
    }
    if (name == "beds") {
        Reader reader{.bytes = bytes};
        map.bed_scale = reader.read_u32();
        return !reader.is_truncated;
    }
    return true;
}

std::span<const std::uint8_t> get_bytes(const std::string& file) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are read as bytes.
    return {reinterpret_cast<const std::uint8_t*>(file.data()), file.size()};
}

std::string_view get_text(const std::vector<std::uint8_t>& bytes) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are written as bytes.
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::int64_t get_shortest_distance(std::int32_t from, std::int32_t to) {
    const std::int64_t half = kWorldCells / 2;
    const std::int64_t apart = (std::int64_t{to} - from) % kWorldCells;
    if (apart < -half) {
        return apart + kWorldCells;
    }
    return apart >= half ? apart - kWorldCells : apart;
}

bool is_in_world(std::int32_t cells) {
    return cells >= -kWorldCells / 2 && cells < kWorldCells / 2;
}

std::int16_t get_height(const Map& map, std::int64_t column, std::int64_t row) {
    const std::int64_t across = map.size;
    return map.heights[static_cast<std::size_t>(((row % across) * across) + (column % across))];
}

std::int16_t get_height_below(const Map& map, const Map::Node& node) {
    const std::int64_t square = get_square_size(map);
    return get_height(map, (node.x + (kWorldCells / 2)) / square,
                      (node.z + (kWorldCells / 2)) / square);
}

// Stops at 20, since a broken map can be wrong in a million places.
void add_fault(std::vector<std::string>& faults, const char* message, std::size_t index,
               const char* kind = "river node") {
    constexpr std::size_t kMost = 20;
    if (faults.size() < kMost) {
        faults.push_back(std::string(message) + " (" + kind + " " + std::to_string(index) + ")");
    }
}

std::size_t get_square_index(const Map& map, std::int64_t column, std::int64_t row) {
    const std::int64_t across = map.size;
    return static_cast<std::size_t>(((((row % across) + across) % across) * across) +
                                    (((column % across) + across) % across));
}

// Does the water of this square go this way?
bool has_direction(const Map& map, std::int64_t column, std::int64_t row, std::int64_t east,
                   std::int64_t south) {
    const std::uint8_t way = map.down[get_square_index(map, column, row)];
    return way < Map::kNoDirection && Map::kDirections.at(way).east == east &&
           Map::kDirections.at(way).south == south;
}

void check_direction(const Map& map, std::int64_t column, std::int64_t row,
                     std::vector<std::string>& faults) {
    const std::size_t square = get_square_index(map, column, row);
    const std::uint8_t way = map.down[square];
    if (map.shaped[square] > Map::ShapedBy::Sediment) {
        add_fault(faults, "the shape of a square is not one that is known", square, "square");
    }
    if (way > Map::kNoDirection || (way < Map::kNoDirection) != (map.heights[square] > 0)) {
        add_fault(faults, "the water of a square of land goes nowhere, or the sea's goes somewhere",
                  square, "square");
        return;
    }
    if (way == Map::kNoDirection) {
        return;
    }
    const std::int64_t east = Map::kDirections.at(way).east;
    const std::int64_t south = Map::kDirections.at(way).south;
    // Diagonal water crosses whatever runs between the other two squares.
    if (east != 0 && south != 0 &&
        (has_direction(map, column + east, row, -east, south) ||
         has_direction(map, column, row + south, east, -south))) {
        add_fault(faults, "the water of a square crosses the water of another", square, "square");
    }
}

void check_directions(const Map& map, std::vector<std::string>& faults) {
    for (std::int64_t row = 0; row < map.size; ++row) {
        for (std::int64_t column = 0; column < map.size; ++column) {
            check_direction(map, column, row, faults);
        }
    }
    enum class State : std::uint8_t { No, Now, Done };
    std::vector<State> states(map.heights.size(), State::No);
    std::vector<std::size_t> path;
    for (std::size_t start = 0; start < states.size(); ++start) {
        path.clear();
        std::size_t square = start;
        while (states[square] == State::No && map.down[square] < Map::kNoDirection) {
            states[square] = State::Now;
            path.push_back(square);
            const Map::Direction way = Map::kDirections.at(map.down[square]);
            const auto across = static_cast<std::size_t>(map.size);
            square = get_square_index(map, static_cast<std::int64_t>(square % across) + way.east,
                                      static_cast<std::int64_t>(square / across) + way.south);
        }
        if (states[square] == State::Now) {
            add_fault(faults, "the water of a square runs in a ring", square, "square");
        }
        for (const std::size_t visited : path) {
            states[visited] = State::Done;
        }
    }
}

void check_node(const Map& map, std::size_t index, std::vector<std::string>& faults) {
    const Map::Node& node = map.rivers[index];
    if (!is_in_world(node.x) || !is_in_world(node.z)) {
        add_fault(faults, "a river is outside the world", index);
        return;
    }
    if (node.height < 0 || get_height_below(map, node) <= 0) {
        add_fault(faults, "a river is not on land", index);
    }
    const std::int64_t square = get_square_size(map);
    const std::int64_t column = (node.x + (kWorldCells / 2)) / square;
    const std::int64_t row = (node.z + (kWorldCells / 2)) / square;
    const auto water = [&](std::int64_t at_column, std::int64_t at_row) {
        return get_water_place(map.seed, map.size, static_cast<std::int32_t>(at_column),
                               static_cast<std::int32_t>(at_row));
    };
    if (water(column, row) != MapPlace{.x = node.x, .z = node.z}) {
        add_fault(faults, "a river is not at the water of its square", index);
    }
    if (node.lake != Map::kNone &&
        (node.lake >= map.lakes.size() || map.lakes[node.lake].level != node.height)) {
        add_fault(faults, "a river under a lake is not at the lake's level", index);
    }
    if (node.down == Map::kNone) {
        return;
    }
    if (node.down >= map.rivers.size() || node.down == index) {
        add_fault(faults, "a river goes nowhere", index);
        return;
    }
    const Map::Node& next = map.rivers[node.down];
    const std::uint8_t way = map.down[get_square_index(map, column, row)];
    if (way >= Map::kNoDirection ||
        water(column + Map::kDirections.at(way).east, row + Map::kDirections.at(way).south) !=
            MapPlace{.x = next.x, .z = next.z}) {
        add_fault(faults, "a river does not go the way the water of its square goes", index);
    }
    if (next.height > node.height) {
        add_fault(faults, "a river runs uphill", index);
    }
    if (next.flow < node.flow) {
        add_fault(faults, "a river loses water", index);
    }
    // Neighbouring squares hold places at most two squares apart.
    const std::int64_t reach = std::int64_t{get_square_size(map)} * 2;
    const bool is_near = std::abs(get_shortest_distance(node.x, next.x)) <= reach &&
                         std::abs(get_shortest_distance(node.z, next.z)) <= reach;
    if (!is_near) {
        add_fault(faults, "a river jumps", index);
    }
}

struct Offset {
    std::int64_t x = 0;
    std::int64_t z = 0;
};
// Positive on one side of the line from `tail` to `head`, negative on the
// other.
std::int64_t compute_side(Offset tail, Offset head, Offset place) {
    return ((head.x - tail.x) * (place.z - tail.z)) - ((head.z - tail.z) * (place.x - tail.x));
}

// Rivers that meet at a node do not cross.
bool is_crossing(const Map& map, std::size_t one, std::size_t other) {
    const Map::Node& a = map.rivers[one];
    const Map::Node& c = map.rivers[other];
    if (a.down >= map.rivers.size() || c.down >= map.rivers.size() || a.down == c.down ||
        a.down == other || c.down == one) {
        return false;
    }
    const Map::Node& b = map.rivers[a.down];
    const Map::Node& d = map.rivers[c.down];
    // Measured from the first place, the short way round.
    const Offset here = {};
    const Offset next = {
        .x = get_shortest_distance(a.x, b.x),
        .z = get_shortest_distance(a.z, b.z),
    };
    const Offset there = {
        .x = get_shortest_distance(a.x, c.x),
        .z = get_shortest_distance(a.z, c.z),
    };
    const Offset beyond = {
        .x = there.x + get_shortest_distance(c.x, d.x),
        .z = there.z + get_shortest_distance(c.z, d.z),
    };
    const auto opposite = [](std::int64_t left, std::int64_t right) {
        return (left > 0 && right < 0) || (left < 0 && right > 0);
    };
    return opposite(compute_side(here, next, there), compute_side(here, next, beyond)) &&
           opposite(compute_side(there, beyond, here), compute_side(there, beyond, next));
}

// A stretch of river is at most two squares long, so only near ones are
// compared.
void check_crossings(const Map& map, std::vector<std::string>& faults) {
    const std::int64_t square = get_square_size(map);
    const std::int64_t across = map.size;
    const auto square_of = [&](std::int64_t column, std::int64_t row) {
        return static_cast<std::uint64_t>(((((row % across) + across) % across) * across) +
                                          (((column % across) + across) % across));
    };
    std::unordered_multimap<std::uint64_t, std::uint32_t> starts;
    starts.reserve(map.rivers.size());
    for (std::uint32_t node = 0; node < map.rivers.size(); ++node) {
        const Map::Node& at = map.rivers[node];
        if (is_in_world(at.x) && is_in_world(at.z)) {
            starts.emplace(
                square_of((at.x + (kWorldCells / 2)) / square, (at.z + (kWorldCells / 2)) / square),
                node);
        }
    }
    for (const auto& [where, node] : starts) {
        const auto column = static_cast<std::int64_t>(where) % across;
        const auto row = static_cast<std::int64_t>(where) / across;
        for (std::int64_t beside = 0; beside < 25; ++beside) {
            const auto [first, last] =
                starts.equal_range(square_of(column + (beside % 5) - 2, row + (beside / 5) - 2));
            for (auto other = first; other != last; ++other) {
                if (other->second > node && is_crossing(map, node, other->second)) {
                    add_fault(faults, "a river crosses another without meeting it", node);
                }
            }
        }
    }
}

void check_loops(const Map& map, std::vector<std::string>& faults) {
    enum class State : std::uint8_t { No, Now, Done };
    std::vector<State> states(map.rivers.size(), State::No);
    std::vector<std::size_t> path;
    for (std::size_t start = 0; start < map.rivers.size(); ++start) {
        path.clear();
        std::size_t node = start;
        while (node < map.rivers.size() && states[node] == State::No) {
            states[node] = State::Now;
            path.push_back(node);
            node = map.rivers[node].down;
        }
        if (node < map.rivers.size() && states[node] == State::Now) {
            add_fault(faults, "a river runs in a ring", node);
        }
        for (const std::size_t visited : path) {
            states[visited] = State::Done;
        }
    }
}

// Sums the height differences across one line of the grid.
std::int64_t compute_difference(const Map& map, std::int64_t line) {
    std::int64_t sum = 0;
    for (std::int64_t along = 0; along < map.size; ++along) {
        sum += std::abs(get_height(map, line, along) - get_height(map, line + 1, along));
        sum += std::abs(get_height(map, along, line) - get_height(map, along, line + 1));
    }
    return sum;
}

// A coast along the edge is steep at its neighbours too. Heights that do not
// meet stand out from both.
void check_edge(const Map& map, std::vector<std::string>& faults) {
    const std::int64_t last = map.size - 1;
    const std::int64_t at_edge = compute_difference(map, last);
    const std::int64_t near_edge = compute_difference(map, last - 1) + compute_difference(map, 0);
    if (at_edge > near_edge) {
        faults.emplace_back("the heights do not meet across the edge of the grid");
    }
}

} // namespace

Map flatten(Map map, std::int16_t height) {
    std::ranges::fill(map.heights, height);
    std::ranges::fill(map.down, std::uint8_t{0});
    std::ranges::fill(map.relief, std::uint8_t{0});
    std::ranges::fill(map.shaped, Map::ShapedBy::Sediment);
    std::ranges::fill(map.raised, height);
    std::ranges::fill(map.cover, std::uint8_t{0});
    std::ranges::fill(map.sediment, std::uint8_t{255});
    map.rivers.clear();
    map.lakes.clear();
    return map;
}

std::int32_t get_square_size(const Map& map) {
    return static_cast<std::int32_t>(kWorldCells / map.size);
}

MapPlace get_water_place(std::uint64_t seed, std::int32_t across, std::int32_t column,
                         std::int32_t row) {
    const auto mask = static_cast<std::uint32_t>(across - 1);
    const std::uint64_t east = static_cast<std::uint32_t>(column) & mask;
    const std::uint64_t south = static_cast<std::uint32_t>(row) & mask;
    const std::uint64_t mixed = chance::scramble(seed ^ chance::scramble((south << 32U) | east));
    const std::int64_t square = kWorldCells / across;
    // From 0.3 to 0.7 of the way across the square.
    const auto within = [square](std::uint64_t chance) {
        return ((square * 3) / 10) +
               ((((square * 4) / 10) * static_cast<std::int64_t>(chance)) / 65536);
    };
    return {
        .x = static_cast<std::int32_t>((static_cast<std::int64_t>(east) * square) +
                                       within(mixed & 0xffffU) - (kWorldCells / 2)),
        .z = static_cast<std::int32_t>((static_cast<std::int64_t>(south) * square) +
                                       within((mixed >> 16U) & 0xffffU) - (kWorldCells / 2)),
    };
}

bool save_map(const Map& map, const char* path) {
    struct Section {
        std::string_view name;
        std::vector<std::uint8_t> bytes;
    };
    std::vector<std::uint8_t> beds;
    append_number(beds, map.bed_scale, 4);
    const std::array<Section, 11> sections = {
        Section{.name = "heights", .bytes = make_heights_section(map.heights)},
        Section{.name = "down", .bytes = make_bytes_section(map.down)},
        Section{.name = "relief", .bytes = make_bytes_section(map.relief)},
        Section{.name = "shaped", .bytes = make_bytes_section(map.shaped)},
        Section{.name = "raised", .bytes = make_heights_section(map.raised)},
        Section{.name = "cover", .bytes = make_bytes_section(map.cover)},
        Section{.name = "sediment", .bytes = make_bytes_section(map.sediment)},
        Section{.name = "rain", .bytes = make_bytes_section(map.rain)},
        Section{.name = "beds", .bytes = beds},
        Section{.name = "rivers", .bytes = make_rivers_section(map)},
        Section{.name = "lakes", .bytes = make_lakes_section(map)},
    };

    std::vector<std::uint8_t> head;
    head.insert(head.end(), kMagic.begin(), kMagic.end());
    append_number(head, kVersion, 4);
    append_signed(head, map.size);
    append_number(head, map.seed, 8);
    append_number(head, sections.size(), 4);
    // Each section is listed by name, start and length.
    std::uint64_t start = head.size() + (sections.size() * (kNameSize + 16));
    for (const Section& section : sections) {
        append_name(head, section.name);
        append_number(head, start, 8);
        append_number(head, section.bytes.size(), 8);
        start += section.bytes.size();
    }

    std::vector<std::string_view> parts = {get_text(head)};
    for (const Section& section : sections) {
        parts.push_back(get_text(section.bytes));
    }
    return files::write(path, parts);
}

std::optional<Map> load_map(const char* path) {
    const std::optional<std::string> read = files::read(path);
    if (!read) {
        return std::nullopt;
    }
    const std::span<const std::uint8_t> file = get_bytes(*read);
    if (file.size() < kMagic.size() || !std::equal(kMagic.begin(), kMagic.end(), file.begin())) {
        return std::nullopt;
    }
    Reader head{.bytes = file, .at = kMagic.size()};
    if (head.read_u32() != kVersion) {
        return std::nullopt;
    }
    Map map;
    map.size = head.read_i32();
    map.seed = head.read(8);
    const std::uint32_t sections = head.read_u32();
    for (std::uint32_t section = 0; section < sections; ++section) {
        std::array<char, kNameSize + 1> name{};
        for (std::size_t letter = 0; letter < kNameSize; ++letter) {
            name.at(letter) = static_cast<char>(head.read(1));
        }
        const std::uint64_t start = head.read(8);
        const std::uint64_t size = head.read(8);
        if (head.is_truncated || start > file.size() || size > file.size() - start) {
            return std::nullopt;
        }
        const auto bytes = file.subspan(start, size);
        if (!read_section(name.data(), bytes, map)) {
            return std::nullopt;
        }
    }
    if (head.is_truncated) {
        return std::nullopt;
    }
    return map;
}

std::vector<std::string> find_map_faults(const Map& map) {
    std::vector<std::string> faults;
    const bool sized = map.size >= 2 && map.size <= 32768 &&
                       std::has_single_bit(static_cast<std::uint32_t>(map.size)) &&
                       map.heights.size() ==
                           static_cast<std::size_t>(map.size) * static_cast<std::size_t>(map.size);
    if (!sized) {
        faults.emplace_back("the grid of heights is not a power of two each way");
        return faults;
    }
    if (map.down.size() != map.heights.size() || map.relief.size() != map.heights.size() ||
        map.shaped.size() != map.heights.size()) {
        faults.emplace_back("there is not a way, a relief and a shape for every square");
        return faults;
    }
    if (map.raised.size() != map.heights.size() || map.cover.size() != map.heights.size() ||
        map.sediment.size() != map.heights.size() || map.rain.size() != map.heights.size() ||
        map.bed_scale == 0) {
        faults.emplace_back("there is not rock, sediment and rain for every square, or the beds "
                            "have no size");
        return faults;
    }
    check_directions(map, faults);
    for (std::size_t node = 0; node < map.rivers.size(); ++node) {
        check_node(map, node, faults);
    }
    check_loops(map, faults);
    check_crossings(map, faults);
    check_edge(map, faults);
    return faults;
}

} // namespace land
