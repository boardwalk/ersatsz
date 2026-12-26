#include "solids.h"

#include "world/pieces.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace measure {

namespace {

// The four columns around a corner, and the corner that each has there.
struct Around {
    std::int32_t x;
    std::int32_t z;
    std::size_t corner;
};
constexpr std::array kAround = std::to_array<Around>({
    {.x = -1, .z = -1, .corner = 3},
    {.x = 0, .z = -1, .corner = 2},
    {.x = -1, .z = 0, .corner = 1},
    {.x = 0, .z = 0, .corner = 0},
});

// In cells.
constexpr float kLookStep = 0.5F;
constexpr float kTiny = 0.01F;

} // namespace

Solids::Solids(const world::Box& envelope)
    : envelope_(envelope), columns_(static_cast<std::size_t>(envelope.size.x) *
                                    static_cast<std::size_t>(envelope.size.z)) {}

void Solids::add(std::int32_t x, std::int32_t z, Solid solid) {
    if (x >= 0 && z >= 0 && x < envelope_.size.x && z < envelope_.size.z) {
        columns_
            .at((static_cast<std::size_t>(z) * static_cast<std::size_t>(envelope_.size.x)) +
                static_cast<std::size_t>(x))
            .push_back(solid);
    }
}

void Solids::add_pieces(const world::Level& level) {
    const world::Position base = world::make_position(envelope_.low);
    const world::Vec3 reach = world::convert_to_metres(envelope_.size);
    for (const world::Piece& piece : level.pieces) {
        if (piece.shape == world::Shape::Ground || piece.rotation != world::Rotation{}) {
            throw std::invalid_argument("a dungeon has a piece that is not a plain box or ramp");
        }
        const world::Vec3 low = world::get_offset(base, piece.position);
        const world::Vec3 high = low + piece.size;
        if (high.x <= 0.0F || high.z <= 0.0F || low.x >= reach.x || low.z >= reach.z) {
            continue;
        }
        const auto get_top = [&](std::int32_t x, std::int32_t z) {
            const float east = (static_cast<float>(x) * world::kCellSize) - low.x;
            const float south = (static_cast<float>(z) * world::kCellSize) - low.z;
            return (low.y + world::get_top_height(piece, east, south)) / world::kCellSize;
        };
        const auto to_cell = [](float metres) {
            return static_cast<std::int32_t>(std::lround(metres / world::kCellSize));
        };
        for (std::int32_t z = std::max(to_cell(low.z), 0);
             z < std::min(to_cell(high.z), envelope_.size.z); ++z) {
            for (std::int32_t x = std::max(to_cell(low.x), 0);
                 x < std::min(to_cell(high.x), envelope_.size.x); ++x) {
                add(x, z,
                    {
                        .bottom = low.y / world::kCellSize,
                        .tops =
                            {
                                get_top(x, z),
                                get_top(x + 1, z),
                                get_top(x, z + 1),
                                get_top(x + 1, z + 1),
                            },
                    });
            }
        }
    }
}

void Solids::add_box(world::Vec3 low, world::Vec3 size) {
    const world::Vec3 high = low + size;
    for (auto z = static_cast<std::int32_t>(std::floor(low.z)); static_cast<float>(z) < high.z;
         ++z) {
        for (auto x = static_cast<std::int32_t>(std::floor(low.x)); static_cast<float>(x) < high.x;
             ++x) {
            add(x, z, {.bottom = low.y, .tops = {high.y, high.y, high.y, high.y}});
        }
    }
}

// Everything outside the envelope counts as solid.
const std::vector<Solid>& Solids::get_column(std::int32_t x, std::int32_t z) const {
    static const std::vector<Solid> kRock = {
        {
            .bottom = std::numeric_limits<float>::lowest(),
            .tops = {1e9F, 1e9F, 1e9F, 1e9F},
        },
    };
    if (x < 0 || z < 0 || x >= envelope_.size.x || z >= envelope_.size.z) {
        return kRock;
    }
    return columns_.at((static_cast<std::size_t>(z) * static_cast<std::size_t>(envelope_.size.x)) +
                       static_cast<std::size_t>(x));
}

std::vector<float> Solids::find_floors(std::int32_t x, std::int32_t z) const {
    std::vector<float> floors;
    for (const Around& around : kAround) {
        for (const Solid& solid : get_column(x + around.x, z + around.z)) {
            floors.push_back(solid.tops.at(around.corner));
        }
    }
    std::ranges::sort(floors);
    const auto [first, last] =
        std::ranges::unique(floors, [](float a, float b) { return b - a < kTiny; });
    floors.erase(first, last);
    std::erase_if(floors, [&](float height) {
        return height > static_cast<float>(envelope_.size.y) || !is_free(x, z, height);
    });
    return floors;
}

bool Solids::is_free(std::int32_t x, std::int32_t z, float height) const {
    return std::ranges::all_of(kAround, [&](const Around& around) {
        return std::ranges::all_of(get_column(x + around.x, z + around.z), [&](const Solid& solid) {
            return solid.tops.at(around.corner) <= height + kTiny ||
                   solid.bottom >= height + kBodyHeight;
        });
    });
}

float Solids::find_top_below(std::int32_t x, std::int32_t z, float height) const {
    float highest = -1.0F;
    for (const Around& around : kAround) {
        for (const Solid& solid : get_column(x + around.x, z + around.z)) {
            const float top = solid.tops.at(around.corner);
            if (top <= height + kTiny) {
                highest = std::max(highest, top);
            }
        }
    }
    return highest;
}

bool Solids::is_solid(world::Vec3 at) const {
    const float x = std::floor(at.x);
    const float z = std::floor(at.z);
    return std::ranges::any_of(
        get_column(static_cast<std::int32_t>(x), static_cast<std::int32_t>(z)),
        [&](const Solid& solid) {
            return solid.bottom <= at.y &&
                   at.y < world::interpolate_top(solid.tops, at.x - x, at.z - z);
        });
}

float Solids::measure_clear(world::Vec3 from, world::Vec3 way, float reach) const {
    float along = kLookStep;
    while (along < reach && !is_solid(from + (way * along))) {
        along += kLookStep;
    }
    return std::min(along, reach);
}

bool Solids::can_see(world::Vec3 from, world::Vec3 to) const {
    const world::Vec3 way = to - from;
    const float length = std::sqrt((way.x * way.x) + (way.y * way.y) + (way.z * way.z));
    return length <= 0.0F || measure_clear(from, way * (1.0F / length), length) >= length;
}

} // namespace measure
