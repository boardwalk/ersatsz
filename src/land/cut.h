#pragma once

#include "land/beds.h"
#include "land/map_land.h"
#include "world/pieces.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace land {

// Ground cut along the walls of its beds: see docs/land.md. Corners are
// north-west, north-east, south-west, south-east.
struct LandSquare {
    std::array<const MapLand::Ground*, 4> corners{};
    // Of the smooth ground over two blocks. Says how far in a hollow reaches.
    std::array<std::int64_t, 4> rise{};
    std::int32_t block_size = 0;
};

// A square with no wall or hollow is one slope.
[[nodiscard]] bool should_cut(const LandSquare& square, bool hollows);

// In steps, carried on beyond the terrace's own walls and never below the sea.
[[nodiscard]] std::int32_t get_terrace_top(const MapLand& land, const Bedding& beds,
                                           const MapLand::Ground& at, Terrace terrace);

[[nodiscard]] world::Surface choose_surface(const std::array<std::int32_t, 4>& tops,
                                            std::int32_t block);

struct CutNode {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t top = 0;
    std::int32_t floor = 0;
    std::int32_t roof = 0;
    std::int32_t edge = -1;
};

// A patch of one terrace's ground, counter-clockwise seen from above.
struct CutPart {
    Terrace terrace;
    bool has_hollow = false;
    // The hollow's floor carries on from this terrace's ground.
    Terrace terrace_below;
    world::Surface surface = world::Surface::Grass;
    std::vector<CutNode> nodes;
};

// A wall of a bed or the back of a hollow, upright between two places. A bed's
// wall is kept even with no height, since it may have height in bigger blocks.
struct CutWall {
    std::array<std::int32_t, 2> x{};
    std::array<std::int32_t, 2> z{};
    std::array<std::int32_t, 2> low{};
    std::array<std::int32_t, 2> high{};
    // The terraces that its bottom and top turn into in bigger blocks.
    Terrace low_terrace;
    Terrace high_terrace;
    // The way it faces, of length one.
    float out_x = 0.0F;
    float out_z = 0.0F;
    std::int32_t edge = -1;
    // The hollow's roof at each end, or `low` if the wall is not split there.
    // The split keeps its sides the same as those of whatever it meets.
    std::array<std::int32_t, 2> split{};
};

// A wall's corners in order round its edge, counter-clockwise from the front. Its triangles
// fan out from the corner `from`, which is where the wall is split, if it is.
struct WallCorner {
    std::size_t end = 0;
    std::int32_t height = 0;
    bool is_high = false;
};
struct WallOutline {
    std::vector<WallCorner> corners;
    std::size_t from = 0;
};
[[nodiscard]] WallOutline make_wall_outline(const CutWall& wall);

struct CutSquare {
    std::vector<BedEdge> edges;
    std::vector<CutPart> parts;
    std::vector<CutWall> walls;
};

[[nodiscard]] CutSquare cut_square(const MapLand& land, const LandSquare& square, bool hollows);

// In steps. `floor` and `roof` only mean something over a hollow.
struct CutHeights {
    float top = 0.0F;
    float floor = 0.0F;
    float roof = 0.0F;
};
// Nothing if the place is not on the part.
[[nodiscard]] std::optional<CutHeights> find_heights(const CutPart& part, float x, float z);

// A stretch of squares, with the ground one block beyond it all round, which
// says how far in hollows reach.
class LandSquares {
public:
    LandSquares(const MapLand& land, std::int32_t x, std::int32_t z, std::int32_t wide,
                std::int32_t deep, std::int32_t block);

    [[nodiscard]] const MapLand::Ground& get_ground(std::int32_t i, std::int32_t j) const;

    [[nodiscard]] LandSquare make_square(std::int32_t i, std::int32_t j, bool hollows) const;

private:
    std::int32_t deep_;
    std::int32_t block_;
    std::vector<MapLand::Ground> grounds_;
};

struct CutPlace {
    std::int32_t x = 0;
    std::int32_t z = 0;
    Terrace terrace;
};

// Finds where ground from a square of half the size belongs on this one, so
// that fine ground can turn into coarse ground.
class SquareWalls {
public:
    // The ground at the square's corners has to outlast this.
    SquareWalls(const MapLand& land, const LandSquare& square);
    ~SquareWalls();
    SquareWalls(SquareWalls&&) noexcept;
    SquareWalls& operator=(SquareWalls&&) noexcept;
    SquareWalls(const SquareWalls&) = delete;
    SquareWalls& operator=(const SquareWalls&) = delete;

    [[nodiscard]] CutPlace find_nearest(std::int32_t x, std::int32_t z, Terrace terrace);
    // For a place on an edge's line, at the top of its wall or at the foot.
    [[nodiscard]] CutPlace find_nearest(std::int32_t x, std::int32_t z, const BedEdge& edge,
                                        bool top);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace land
