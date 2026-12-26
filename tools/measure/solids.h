#pragma once

#include "sim/sim.h"
#include "world/level.h"
#include "world/position.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Everything solid inside the envelope of a dungeon, by column of cells. Heights are
// in cells above its lowest corner.
namespace measure {

constexpr float kBodyHeight =
    2.0F * (sim::kCharacterHalfHeight + sim::kCharacterRadius) / world::kCellSize;

struct Solid {
    float bottom = 0.0F;
    std::array<float, 4> tops{}; // north-west, north-east, south-west, south-east
};

class Solids {
public:
    Solids() = default;
    explicit Solids(const world::Box& envelope);

    void add_pieces(const world::Level& level);
    // `low` and `size` are relative to the envelope.
    void add_box(world::Vec3 low, world::Vec3 size);

    // The heights where a body can stand on the corner between four cells.
    [[nodiscard]] std::vector<float> find_floors(std::int32_t x, std::int32_t z) const;
    // Checks the four cells around a corner.
    [[nodiscard]] bool is_free(std::int32_t x, std::int32_t z, float height) const;
    // Returns the highest top below a height, or -1.
    [[nodiscard]] float find_top_below(std::int32_t x, std::int32_t z, float height) const;
    // Returns how far one can see along a direction of length 1, in cells.
    [[nodiscard]] float measure_clear(world::Vec3 from, world::Vec3 way, float reach) const;
    // Checks the line between two points, in cells.
    [[nodiscard]] bool can_see(world::Vec3 from, world::Vec3 to) const;

private:
    [[nodiscard]] const std::vector<Solid>& get_column(std::int32_t x, std::int32_t z) const;
    [[nodiscard]] bool is_solid(world::Vec3 at) const;
    void add(std::int32_t x, std::int32_t z, Solid solid);

    world::Box envelope_;
    std::vector<std::vector<Solid>> columns_;
};

} // namespace measure
