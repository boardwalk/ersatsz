#pragma once

#include "land/beds.h"
#include "land/map_land.h"
#include "world/pieces.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

// Where the walls of a map's land run, and the ground cut along them.
//
// The rock of a map's land is in beds, and where a hard bed ends the ground
// stands in a wall: see land/beds.h. Where the wall runs is a line on the
// ground, the line along which the smooth ground of the beds passes the
// height at which the bed gives out. It is not a line of the grid, and a
// square of ground that it crosses is not all one slope: it is the ground of
// the terrace below as far as the line, the ground of the terrace above
// beyond it, and an upright wall between the two. Under the edge of a hard
// bed there is a hollow besides, which reaches in from the wall a little way.
//
// So such a square is cut. Each terrace has ground of its own over the whole
// square, as if it carried on: a sheet with a height at each corner, like any
// square of ground. The square is divided into four triangles round its
// middle, and each triangle along the lines of the walls that cross it, and
// each part is given the ground of the terrace it belongs to. Where the lines
// cross the sides of the square goes by the ground at the two corners of the
// side and nothing else, so the squares either side of it agree, and the wall
// carries on from one into the next without a gap.
//
// All of it is whole numbers. Places on a square are in steps east and south
// of its north-west corner, and heights in steps above the sea.
namespace land {

// A square of a map's land: the ground at its corners, north-west,
// north-east, south-west and south-east; how far the smooth ground of the
// beds rises about each corner, see `bed_rise`; and how many cells across
// it is.
struct LandSquare {
    std::array<const MapLand::Ground*, 4> corners{};
    std::array<std::int64_t, 4> rise{};
    std::int32_t block = 0;
};

// How far the smooth ground of the beds rises about a place, in the beds'
// own measure, over two blocks: from the ground one block west, east, north
// and south of it. This says how far in a hollow reaches there, which is so
// many cells along the ground.
[[nodiscard]] std::int64_t bed_rise(const MapLand::Ground& west, const MapLand::Ground& east,
                                    const MapLand::Ground& north, const MapLand::Ground& south);

// Whether a square may have a wall or a hollow in it, and so has to be cut.
// One that may not is one slope, like any square of ground.
[[nodiscard]] bool may_be_cut(const LandSquare& square, bool hollows);

// How high the ground of a terrace is at a place, in steps above the sea,
// carried on beyond the terrace's own walls: the place's own ground if that
// is the terrace it is on. Nowhere under the sea, which is level.
[[nodiscard]] std::int32_t terrace_top(const MapLand& land, const Bedding& beds,
                                       const MapLand::Ground& at, Terrace terrace);

// What the top of a square of a map's ground is made of, from how high it
// is at its corners, in steps.
[[nodiscard]] world::Surface ground_surface(const std::array<std::int32_t, 4>& tops,
                                            std::int32_t block);

// A corner of a part of a cut square.
struct CutNode {
    std::int32_t x = 0;
    std::int32_t z = 0;
    // How high the part's ground is here; and, under a part that is over a
    // hollow, the floor and the roof of the hollow.
    std::int32_t top = 0;
    std::int32_t floor = 0;
    std::int32_t roof = 0;
    // Which of the square's edges this corner is on the line of, if any.
    std::int32_t edge = -1;
};

// A part of a cut square: a patch of the ground of one terrace, with its
// corners in order round it, counter-clockwise seen from above.
struct CutPart {
    Terrace terrace;
    // Whether there is a hollow under it; and the terrace below, whose
    // ground the floor of the hollow carries on from.
    bool hollow = false;
    Terrace under;
    world::Surface surface = world::Surface::Grass;
    std::vector<CutNode> nodes;
};

// An upright face in a cut square: the wall of a bed, or the back of a
// hollow. It stands on the line between two places, and at each goes from
// one height up to another. The wall of a bed is here even where it has no
// height at either end, as it has not where the beds do not show.
struct CutWall {
    std::array<std::int32_t, 2> x{};
    std::array<std::int32_t, 2> z{};
    std::array<std::int32_t, 2> low{};
    std::array<std::int32_t, 2> high{};
    // The terraces whose ground its bottom and its top are part of or stand
    // for: what they turn into where the wall is not made out.
    Terrace low_on;
    Terrace high_on;
    // The way it faces, east and south: one long.
    float out_x = 0.0F;
    float out_z = 0.0F;
    // Which of the square's edges it is on the line of: none for the back
    // of a hollow.
    std::int32_t edge = -1;
    // The wall of a bed whose kind has hollows under it is divided at each
    // end at the height of the hollow's roof there, whether or not there is
    // a hollow just there: so that its sides are the sides of whatever it
    // meets, which where a hollow begins is the back of the hollow below
    // the roof and the wall over the hollow above it. How high it is
    // divided at each end; the height of its bottom there if it is not. As
    // triangles a divided wall is from one of those places to each of its
    // other corners in turn: the one at its first end if there is one.
    std::array<std::int32_t, 2> divided{};
};

struct CutSquare {
    // The edges of beds that have to do with the square, lowest first.
    std::vector<BedEdge> edges;
    std::vector<CutPart> parts;
    std::vector<CutWall> walls;
};

// A square of a map's land, cut along the walls that cross it. `hollows` is
// whether what is hollowed out under the edges of beds is in it.
[[nodiscard]] CutSquare cut_square(const MapLand& land, const LandSquare& square, bool hollows);

// How high a part of a cut square is over a place on the square, in steps:
// its ground, and its floor and roof if it is over a hollow. Nothing if the
// place is not on the part. The part's ground over its outline is the
// triangles from its first corner to each pair of corners after it, which is
// how it is drawn.
struct CutHeights {
    float top = 0.0F;
    float floor = 0.0F;
    float roof = 0.0F;
};
[[nodiscard]] std::optional<CutHeights> heights_at(const CutPart& part, float x, float z);

// The squares of a stretch of a map's land in blocks of one size, ready to
// be cut: the ground at every corner of the stretch and one block beyond it
// all round, which is what says how far in the hollows reach. The stretch
// starts at the corner of cell (x, anything, z), which is a corner of
// blocks, and is whole numbers of blocks each way.
class LandSquares {
public:
    LandSquares(const MapLand& land, std::int32_t x, std::int32_t z, std::int32_t wide,
                std::int32_t deep, std::int32_t block);

    // The ground at a corner: so many blocks east and south of the
    // stretch's own, from one block before it to one block past its end.
    [[nodiscard]] const MapLand::Ground& ground(std::int32_t i, std::int32_t j) const;

    // A square of the stretch, with what its corners rise by if hollows are
    // wanted.
    [[nodiscard]] LandSquare square(std::int32_t i, std::int32_t j, bool hollows) const;

private:
    std::int32_t deep_;
    std::int32_t block_;
    std::vector<MapLand::Ground> grounds_;
};

// A place on a square that is on the ground of a terrace.
struct CutPlace {
    std::int32_t x = 0;
    std::int32_t z = 0;
    Terrace terrace;
};

// Where the walls run across a square, to ask where on it a place belongs
// that is on the ground of some terrace in a square of half the size.
//
// The walls of a square of half the size do not run quite where this
// square's do: each goes by the ground at its own corners. So that the
// ground drawn in the smaller squares can turn into the ground drawn in
// this one, each corner of the smaller has somewhere to go to on this: a
// corner on the line of a wall goes to the line of the same wall here, and
// any other stays where it is if this square has it on the same terrace,
// and if not goes to the nearest place that is. A terrace or a wall that
// this square does not have is taken for the nearest that it does have.
// Along a side of this square, and along a line from a corner of it to its
// middle, all of that goes by the ground at the two ends of the line alone:
// so the squares either side agree.
class SquareWalls {
public:
    // The ground at the square's corners has to outlast this.
    SquareWalls(const MapLand& land, const LandSquare& square);
    ~SquareWalls();
    SquareWalls(SquareWalls&&) noexcept;
    SquareWalls& operator=(SquareWalls&&) noexcept;
    SquareWalls(const SquareWalls&) = delete;
    SquareWalls& operator=(const SquareWalls&) = delete;

    // Where a place on the ground of `terrace` belongs.
    [[nodiscard]] CutPlace nearest(std::int32_t x, std::int32_t z, Terrace terrace);
    // And a place on the line of an edge: at the top of its wall, or at the
    // foot.
    [[nodiscard]] CutPlace nearest(std::int32_t x, std::int32_t z, const BedEdge& edge, bool top);

private:
    struct Lines;
    std::unique_ptr<Lines> lines_;
};

} // namespace land
