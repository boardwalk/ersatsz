#include "land/map.h"

#include "chance/chance.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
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

// --- Bytes, lowest first --------------------------------------------------

void put(std::vector<std::uint8_t>& out, std::uint64_t value, std::size_t bytes) {
    for (std::size_t byte = 0; byte < bytes; ++byte) {
        out.push_back(static_cast<std::uint8_t>(value >> (8U * byte)));
    }
}

void put_signed(std::vector<std::uint8_t>& out, std::int32_t value) {
    put(out, static_cast<std::uint32_t>(value), 4);
}

void put_name(std::vector<std::uint8_t>& out, std::string_view name) {
    for (std::size_t letter = 0; letter < kNameSize; ++letter) {
        out.push_back(letter < name.size() ? static_cast<std::uint8_t>(name[letter]) : 0);
    }
}

// Reads from a stretch of bytes, and remembers if it ever ran out.
struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t at = 0;
    bool short_of_bytes = false;

    std::uint64_t take(std::size_t count) {
        if (bytes.size() - at < count) {
            short_of_bytes = true;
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
    std::uint32_t u32() {
        return static_cast<std::uint32_t>(take(4));
    }
    std::int32_t i32() {
        return static_cast<std::int32_t>(u32());
    }
};

// --- Sections ---------------------------------------------------------------

std::vector<std::uint8_t> heights_section(const std::vector<std::int16_t>& heights) {
    std::vector<std::uint8_t> out;
    out.reserve(heights.size() * 2);
    for (const std::int16_t height : heights) {
        put(out, static_cast<std::uint16_t>(height), 2);
    }
    return out;
}

std::vector<std::uint8_t> rivers_section(const Map& map) {
    std::vector<std::uint8_t> out;
    out.reserve(map.rivers.size() * kNodeSize);
    for (const Map::Node& node : map.rivers) {
        put_signed(out, node.x);
        put_signed(out, node.z);
        put_signed(out, node.height);
        put(out, node.flow, 4);
        put(out, node.down, 4);
        put(out, node.lake, 4);
    }
    return out;
}

std::vector<std::uint8_t> lakes_section(const Map& map) {
    std::vector<std::uint8_t> out;
    out.reserve(map.lakes.size() * kLakeSize);
    for (const Map::Lake& lake : map.lakes) {
        put_signed(out, lake.x);
        put_signed(out, lake.z);
        put_signed(out, lake.level);
        put(out, lake.squares, 4);
    }
    return out;
}

// A grid with a byte for each square.
template <typename Each> std::vector<std::uint8_t> bytes_section(const std::vector<Each>& grid) {
    std::vector<std::uint8_t> out;
    out.reserve(grid.size());
    for (const Each each : grid) {
        out.push_back(static_cast<std::uint8_t>(each));
    }
    return out;
}

// The grids are read a whole grid at a time, not a square at a time: there
// are millions of squares, and a map is read every time the game starts.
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
    // A height is kept with its low byte first, which is how most machines
    // have it anyway.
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
        node.x = reader.i32();
        node.z = reader.i32();
        node.height = reader.i32();
        node.flow = reader.u32();
        node.down = reader.u32();
        node.lake = reader.u32();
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
        lake.x = reader.i32();
        lake.z = reader.i32();
        lake.level = reader.i32();
        lake.squares = reader.u32();
        map.lakes.push_back(lake);
    }
    return true;
}

// A section that is not known is passed over: a newer map may have more.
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
        map.bed_scale = reader.u32();
        return !reader.short_of_bytes;
    }
    return true;
}

std::optional<std::vector<std::uint8_t>> read_file(const char* path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return std::nullopt;
    }
    const std::streamoff size = in.tellg();
    if (size < 0) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.seekg(0);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are read as bytes.
    in.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!in) {
        return std::nullopt;
    }
    return bytes;
}

// --- What is wrong with a map ---------------------------------------------

// How far it is from one place to another along one axis, in cells, the short
// way round the world.
std::int64_t short_way(std::int32_t from, std::int32_t to) {
    const std::int64_t half = kWorldCells / 2;
    const std::int64_t apart = (std::int64_t{to} - from) % kWorldCells;
    if (apart < -half) {
        return apart + kWorldCells;
    }
    return apart >= half ? apart - kWorldCells : apart;
}

bool in_world(std::int32_t cells) {
    return cells >= -kWorldCells / 2 && cells < kWorldCells / 2;
}

std::int16_t height_at(const Map& map, std::int64_t column, std::int64_t row) {
    // Rows and columns here are never less than nothing.
    const std::int64_t across = map.across;
    return map.heights[static_cast<std::size_t>(((row % across) * across) + (column % across))];
}

// The square of the grid that a place is in.
std::int16_t height_under(const Map& map, const Map::Node& node) {
    const std::int64_t square = square_cells(map);
    return height_at(map, (node.x + (kWorldCells / 2)) / square,
                     (node.z + (kWorldCells / 2)) / square);
}

void note(std::vector<std::string>& faults, const char* what, std::size_t which,
          const char* of = "river node") {
    // A broken map can be wrong in a million places; a few are enough to go on.
    constexpr std::size_t kMost = 20;
    if (faults.size() < kMost) {
        faults.push_back(std::string(what) + " (" + of + " " + std::to_string(which) + ")");
    }
}

// The square a column and row of the grid come to, which may be off its
// edge: they wrap.
std::size_t square_at(const Map& map, std::int64_t column, std::int64_t row) {
    const std::int64_t across = map.across;
    return static_cast<std::size_t>(((((row % across) + across) % across) * across) +
                                    (((column % across) + across) % across));
}

// Whether the water of a square goes a given way.
bool goes(const Map& map, std::int64_t column, std::int64_t row, std::int64_t east,
          std::int64_t south) {
    const std::uint8_t way = map.down[square_at(map, column, row)];
    return way < Map::kNoWay && Map::kWays.at(way).east == east &&
           Map::kWays.at(way).south == south;
}

// What is wrong with the way the water of one square goes.
void check_way(const Map& map, std::int64_t column, std::int64_t row,
               std::vector<std::string>& faults) {
    const std::size_t square = square_at(map, column, row);
    const std::uint8_t way = map.down[square];
    if (map.shaped[square] > Map::Shaped::Laid) {
        note(faults, "the shape of a square is not one that is known", square, "square");
    }
    if (way > Map::kNoWay || (way < Map::kNoWay) != (map.heights[square] > 0)) {
        note(faults, "the water of a square of land goes nowhere, or the sea's goes somewhere",
             square, "square");
        return;
    }
    if (way == Map::kNoWay) {
        return;
    }
    // Water that goes corner to corner across four squares crosses whatever
    // goes between the other two of them.
    const std::int64_t east = Map::kWays.at(way).east;
    const std::int64_t south = Map::kWays.at(way).south;
    if (east != 0 && south != 0 &&
        (goes(map, column + east, row, -east, south) ||
         goes(map, column, row + south, east, -south))) {
        note(faults, "the water of a square crosses the water of another", square, "square");
    }
}

// Follows the water of every square down, and says if any comes back on
// itself.
void check_ways(const Map& map, std::vector<std::string>& faults) {
    for (std::int64_t row = 0; row < map.across; ++row) {
        for (std::int64_t column = 0; column < map.across; ++column) {
            check_way(map, column, row, faults);
        }
    }
    enum class Seen : std::uint8_t { No, Now, Done };
    std::vector<Seen> seen(map.heights.size(), Seen::No);
    std::vector<std::size_t> path;
    for (std::size_t start = 0; start < seen.size(); ++start) {
        path.clear();
        std::size_t at = start;
        while (seen[at] == Seen::No && map.down[at] < Map::kNoWay) {
            seen[at] = Seen::Now;
            path.push_back(at);
            const Map::Way way = Map::kWays.at(map.down[at]);
            const auto across = static_cast<std::size_t>(map.across);
            at = square_at(map, static_cast<std::int64_t>(at % across) + way.east,
                           static_cast<std::int64_t>(at / across) + way.south);
        }
        if (seen[at] == Seen::Now) {
            note(faults, "the water of a square runs in a ring", at, "square");
        }
        for (const std::size_t passed : path) {
            seen[passed] = Seen::Done;
        }
    }
}

// What is wrong with one node, taken with the one after it.
void check_node(const Map& map, std::size_t index, std::vector<std::string>& faults) {
    const Map::Node& node = map.rivers[index];
    if (!in_world(node.x) || !in_world(node.z)) {
        note(faults, "a river is outside the world", index);
        return;
    }
    if (node.height < 0 || height_under(map, node) <= 0) {
        note(faults, "a river is not on land", index);
    }
    const std::int64_t square = square_cells(map);
    const std::int64_t column = (node.x + (kWorldCells / 2)) / square;
    const std::int64_t row = (node.z + (kWorldCells / 2)) / square;
    const auto water = [&](std::int64_t at_column, std::int64_t at_row) {
        return water_place(map.seed, map.across, static_cast<std::int32_t>(at_column),
                           static_cast<std::int32_t>(at_row));
    };
    if (water(column, row) != MapPlace{.x = node.x, .z = node.z}) {
        note(faults, "a river is not at the water of its square", index);
    }
    if (node.lake != Map::kNone &&
        (node.lake >= map.lakes.size() || map.lakes[node.lake].level != node.height)) {
        note(faults, "a river under a lake is not at the lake's level", index);
    }
    if (node.down == Map::kNone) {
        return;
    }
    if (node.down >= map.rivers.size() || node.down == index) {
        note(faults, "a river goes nowhere", index);
        return;
    }
    const Map::Node& next = map.rivers[node.down];
    const std::uint8_t way = map.down[square_at(map, column, row)];
    if (way >= Map::kNoWay ||
        water(column + Map::kWays.at(way).east, row + Map::kWays.at(way).south) !=
            MapPlace{.x = next.x, .z = next.z}) {
        note(faults, "a river does not go the way the water of its square goes", index);
    }
    if (next.height > node.height) {
        note(faults, "a river runs uphill", index);
    }
    if (next.flow < node.flow) {
        note(faults, "a river loses water", index);
    }
    // A river goes from a square of the grid to one of those round it, and
    // may be anywhere in either: two squares apart each way at the most.
    const std::int64_t reach = std::int64_t{square_cells(map)} * 2;
    const bool near = std::abs(short_way(node.x, next.x)) <= reach &&
                      std::abs(short_way(node.z, next.z)) <= reach;
    if (!near) {
        note(faults, "a river jumps", index);
    }
}

// Which side of the line from `tail` to `head` a place is on: more than
// nothing on one side, less on the other, nothing on the line.
struct Offset {
    std::int64_t x = 0;
    std::int64_t z = 0;
};
std::int64_t side(Offset tail, Offset head, Offset place) {
    return ((head.x - tail.x) * (place.z - tail.z)) - ((head.z - tail.z) * (place.x - tail.x));
}

// Whether the stretch of river from node `one` to the node after it crosses
// the stretch from node `other` to the node after that, without the two
// having an end in common. Rivers that meet do so at a node.
bool crossing(const Map& map, std::size_t one, std::size_t other) {
    const Map::Node& a = map.rivers[one];
    const Map::Node& c = map.rivers[other];
    if (a.down >= map.rivers.size() || c.down >= map.rivers.size() || a.down == c.down ||
        a.down == other || c.down == one) {
        return false;
    }
    const Map::Node& b = map.rivers[a.down];
    const Map::Node& d = map.rivers[c.down];
    // Everything is measured from the first place, the short way round.
    const Offset here = {};
    const Offset next = {.x = short_way(a.x, b.x), .z = short_way(a.z, b.z)};
    const Offset there = {.x = short_way(a.x, c.x), .z = short_way(a.z, c.z)};
    const Offset beyond = {.x = there.x + short_way(c.x, d.x), .z = there.z + short_way(c.z, d.z)};
    const auto opposite = [](std::int64_t left, std::int64_t right) {
        return (left > 0 && right < 0) || (left < 0 && right > 0);
    };
    return opposite(side(here, next, there), side(here, next, beyond)) &&
           opposite(side(there, beyond, here), side(there, beyond, next));
}

// Says if any river crosses another without meeting it. A stretch of river
// is at most two squares long each way, so only those that start within a
// few squares of each other need looking at.
void check_crossings(const Map& map, std::vector<std::string>& faults) {
    const std::int64_t square = square_cells(map);
    const std::int64_t across = map.across;
    const auto square_of = [&](std::int64_t column, std::int64_t row) {
        return static_cast<std::uint64_t>(((((row % across) + across) % across) * across) +
                                          (((column % across) + across) % across));
    };
    std::unordered_multimap<std::uint64_t, std::uint32_t> starts;
    starts.reserve(map.rivers.size());
    for (std::uint32_t node = 0; node < map.rivers.size(); ++node) {
        const Map::Node& at = map.rivers[node];
        if (in_world(at.x) && in_world(at.z)) {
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
                if (other->second > node && crossing(map, node, other->second)) {
                    note(faults, "a river crosses another without meeting it", node);
                }
            }
        }
    }
}

// Follows every river down, and says if any comes back on itself.
void check_loops(const Map& map, std::vector<std::string>& faults) {
    enum class Seen : std::uint8_t { No, Now, Done };
    std::vector<Seen> seen(map.rivers.size(), Seen::No);
    std::vector<std::size_t> path;
    for (std::size_t start = 0; start < map.rivers.size(); ++start) {
        path.clear();
        std::size_t at = start;
        while (at < map.rivers.size() && seen[at] == Seen::No) {
            seen[at] = Seen::Now;
            path.push_back(at);
            at = map.rivers[at].down;
        }
        if (at < map.rivers.size() && seen[at] == Seen::Now) {
            note(faults, "a river runs in a ring", at);
        }
        for (const std::size_t passed : path) {
            seen[passed] = Seen::Done;
        }
    }
}

// How unlike the heights are across one line of the grid and across the
// line `across` squares on from it, eastwards and southwards together: the
// sum of the differences between each square on the line and the next one on.
std::int64_t unlikeness(const Map& map, std::int64_t line) {
    std::int64_t sum = 0;
    for (std::int64_t along = 0; along < map.across; ++along) {
        sum += std::abs(height_at(map, line, along) - height_at(map, line + 1, along));
        sum += std::abs(height_at(map, along, line) - height_at(map, along, line + 1));
    }
    return sum;
}

// The grid meets itself at its edge, so the heights on either side of the
// edge should be no more unlike than those on either side of the lines next
// to it. A steep coast may lie along the edge, but then it lies along its
// neighbours too; heights that do not meet stand out from both.
void check_edge(const Map& map, std::vector<std::string>& faults) {
    const std::int64_t last = map.across - 1;
    const std::int64_t at_edge = unlikeness(map, last);
    const std::int64_t beside = unlikeness(map, last - 1) + unlikeness(map, 0);
    if (at_edge > beside) {
        faults.emplace_back("the heights do not meet across the edge of the grid");
    }
}

} // namespace

Map flattened(Map map, std::int16_t height) {
    std::ranges::fill(map.heights, height);
    std::ranges::fill(map.down, std::uint8_t{0});
    std::ranges::fill(map.relief, std::uint8_t{0});
    std::ranges::fill(map.shaped, Map::Shaped::Laid);
    // The old rock's top where the ground is, nothing of it in beds, and
    // all of it under as much as water ever laid down.
    std::ranges::fill(map.raised, height);
    std::ranges::fill(map.cover, std::uint8_t{0});
    std::ranges::fill(map.sediment, std::uint8_t{255});
    map.rivers.clear();
    map.lakes.clear();
    return map;
}

std::int32_t square_cells(const Map& map) {
    return static_cast<std::int32_t>(kWorldCells / map.across);
}

MapPlace water_place(std::uint64_t seed, std::int32_t across, std::int32_t column,
                     std::int32_t row) {
    const auto mask = static_cast<std::uint32_t>(across - 1);
    const std::uint64_t east = static_cast<std::uint32_t>(column) & mask;
    const std::uint64_t south = static_cast<std::uint32_t>(row) & mask;
    const std::uint64_t mixed = chance::scrambled(seed ^ chance::scrambled((south << 32U) | east));
    const std::int64_t square = kWorldCells / across;
    // From 0.3 to 0.7 of the way across the square, by a chance out of
    // 65,536.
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
    put(beds, map.bed_scale, 4);
    const std::array<Section, 11> sections = {
        Section{.name = "heights", .bytes = heights_section(map.heights)},
        Section{.name = "down", .bytes = bytes_section(map.down)},
        Section{.name = "relief", .bytes = bytes_section(map.relief)},
        Section{.name = "shaped", .bytes = bytes_section(map.shaped)},
        Section{.name = "raised", .bytes = heights_section(map.raised)},
        Section{.name = "cover", .bytes = bytes_section(map.cover)},
        Section{.name = "sediment", .bytes = bytes_section(map.sediment)},
        Section{.name = "rain", .bytes = bytes_section(map.rain)},
        Section{.name = "beds", .bytes = beds},
        Section{.name = "rivers", .bytes = rivers_section(map)},
        Section{.name = "lakes", .bytes = lakes_section(map)},
    };

    std::vector<std::uint8_t> head;
    head.insert(head.end(), kMagic.begin(), kMagic.end());
    put(head, kVersion, 4);
    put_signed(head, map.across);
    put(head, map.seed, 8);
    put(head, sections.size(), 4);
    // Each section is listed by name, where it starts and how long it is.
    std::uint64_t start = head.size() + (sections.size() * (kNameSize + 16));
    for (const Section& section : sections) {
        put_name(head, section.name);
        put(head, start, 8);
        put(head, section.bytes.size(), 8);
        start += section.bytes.size();
    }

    std::FILE* out = std::fopen(path, "wb");
    if (out == nullptr) {
        return false;
    }
    bool written = std::fwrite(head.data(), 1, head.size(), out) == head.size();
    for (const Section& section : sections) {
        written = written && std::fwrite(section.bytes.data(), 1, section.bytes.size(), out) ==
                                 section.bytes.size();
    }
    return std::fclose(out) == 0 && written;
}

std::optional<Map> load_map(const char* path) {
    const std::optional<std::vector<std::uint8_t>> file = read_file(path);
    if (!file || file->size() < kMagic.size() ||
        !std::equal(kMagic.begin(), kMagic.end(), file->begin())) {
        return std::nullopt;
    }
    Reader head{.bytes = *file, .at = kMagic.size()};
    if (head.u32() != kVersion) {
        return std::nullopt;
    }
    Map map;
    map.across = head.i32();
    map.seed = head.take(8);
    const std::uint32_t sections = head.u32();
    for (std::uint32_t section = 0; section < sections; ++section) {
        std::array<char, kNameSize + 1> name{};
        for (std::size_t letter = 0; letter < kNameSize; ++letter) {
            name.at(letter) = static_cast<char>(head.take(1));
        }
        const std::uint64_t start = head.take(8);
        const std::uint64_t size = head.take(8);
        if (head.short_of_bytes || start > file->size() || size > file->size() - start) {
            return std::nullopt;
        }
        const auto bytes = std::span(*file).subspan(start, size);
        if (!read_section(name.data(), bytes, map)) {
            return std::nullopt;
        }
    }
    if (head.short_of_bytes) {
        return std::nullopt;
    }
    return map;
}

std::vector<std::string> map_faults(const Map& map) {
    std::vector<std::string> faults;
    const bool sized = map.across >= 2 && map.across <= 32768 &&
                       std::has_single_bit(static_cast<std::uint32_t>(map.across)) &&
                       map.heights.size() == static_cast<std::size_t>(map.across) *
                                                 static_cast<std::size_t>(map.across);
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
    check_ways(map, faults);
    for (std::size_t node = 0; node < map.rivers.size(); ++node) {
        check_node(map, node, faults);
    }
    check_loops(map, faults);
    check_crossings(map, faults);
    check_edge(map, faults);
    return faults;
}

} // namespace land
