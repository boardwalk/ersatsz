#pragma once

#include "world/beds.h"
#include "world/map.h"

#include <cstdint>
#include <memory>
#include <optional>

// The land of a map: how high the ground is anywhere, made from what the map
// says of each of its squares.
//
// The ground follows the water. A map has, for each square of land, how high
// its water runs, at a place in the square, and which square that water goes
// to next. A line from each square's water to the next is the bottom of a
// valley, bent where it crosses from the one square to the other, and the
// ground is made round those lines:
//
//   - On a line the ground is as high as the map says the water is, falling
//     evenly from one square's water to the next.
//   - Between lines there is a floor: at each place the heights of the lines
//     near it, each counting for more the nearer it is. With lines at the
//     same height on either side it is level, and with one higher than the
//     other it slopes evenly from one to the other.
//   - Over the floor the ground rises with how far it is from the nearest
//     line, so that half way between two lines there is a ridge. How high the
//     ridges stand is the map's relief for the squares about. What shaped
//     the square says how the rise goes: evenly from the line for ground
//     that water cut, from a wide level floor by steep walls for ground the
//     ice cut, and not until well away from the line for ground that was
//     laid down.
//
// Then the same again, smaller. Between the valleys of the map there are
// valleys a quarter of the size, and between those, valleys a quarter of the
// size again, down to valleys 32 m apart. The smaller valleys are not in the
// map. Each size has a lattice of its own, with a place in every cell of it;
// each place's water runs to whichever of the places round it is most
// steeply downhill, give or take, on the ground as it is made from all the
// bigger valleys, or straight to a bigger valley if one is near. The lines
// that makes are the bottoms of the smaller valleys, and the ground rises
// from them as it does from the bigger ones, by as much for each metre. So
// the valleys of each size run down into those of the size above, and a
// hillside has the same sort of shape whatever size it is.
//
// All of it is whole numbers, and each place of each lattice is found from
// the map and the place alone: so the ground is the same on every machine
// and in whatever order it is asked for. What has been worked out is kept,
// so asking again is quick; it may be asked for from more than one thread.
namespace world {

// Whether a map has what land is made from: a way, a relief and a shape for
// every square of a grid that is a power of two each way.
[[nodiscard]] bool makes_land(const Map& map);

class MapLand {
public:
    // The map has to have what land is made from: see makes_land.
    explicit MapLand(Map map);
    ~MapLand();
    MapLand(const MapLand&) = delete;
    MapLand& operator=(const MapLand&) = delete;
    MapLand(MapLand&&) = delete;
    MapLand& operator=(MapLand&&) = delete;

    [[nodiscard]] const Map& map() const {
        return map_;
    }

    // How high the ground is at the corner of cell (x, anything, z), in
    // steps above the sea: under the sea, how deep. Once round the world it
    // is the same again.
    //
    // `block` is how many cells apart the heights asked for are. Valleys
    // less than four times that apart cannot be told from heights that far
    // apart, and are left out: the ground is put as high as it is between
    // them on the whole.
    [[nodiscard]] std::int32_t height(std::int32_t x, std::int32_t z, std::int32_t block) const;

    // The ground at a place, with what the cutting of the ground needs to
    // know of it besides its height. The rock is in beds, hard and soft: see
    // world/beds.h. Where a hard bed comes to the surface the ground stands
    // in a wall with a nearly level top, and the soft rock under the bed's
    // edge is hollowed out, so that the bed hangs over. The floor of the
    // hollow is the ground at the wall's foot, carried in under the bed.
    // Where the walls run and how the ground is cut along them is in
    // world/land_cut.h.
    struct Ground {
        // How high the top of the ground is, in steps above the sea.
        std::int32_t top = 0;
        // How high it would be if the rock were all one kind, and the same
        // without its smallest valleys, which is what says whether a bed of
        // the rock still stands here.
        std::int32_t smooth = 0;
        std::int32_t broad = 0;
        // What says where the walls of the beds run, and how high the
        // ground of any terrace is here: see `bedding`. Whether the beds
        // are in blocks of the size asked for at all; and if so: how high
        // the ground without its smallest valleys is above the top of the
        // old rock, in the beds' own measure; how much the beds show here,
        // in parts of 65,536; which terrace the ground is on; and no more
        // than how far the first of those is above the bottom edge of that
        // terrace.
        // And how far in under the edge of a bed the water has worked here,
        // in parts of 256 of a cell: most where a valley's line runs, more
        // for a bigger valley, and nothing away from any. A valley's water
        // goes over the edge of a bed where its line crosses the wall, and
        // hollows the wall out behind it.
        bool beds = false;
        std::int32_t alcove = 0;
        std::int64_t bed_smooth = 0;
        std::int32_t shows = 0;
        Terrace terrace;
        std::int64_t over_edge = 0;
    };
    // `block` is as for `height`. Beds are left out of blocks too big to
    // show them.
    [[nodiscard]] Ground ground(std::int32_t x, std::int32_t z, std::int32_t block) const;

    // The beds of the land's rock as blocks of a size show them: see
    // world/beds.h. The walls of the beds run where `bed_smooth` passes the
    // edges of these, which is a line on the ground that blocks do not
    // enter into.
    [[nodiscard]] Bedding bedding(std::int32_t block) const;

    // How high the ground at a place would be, in steps above the sea, if
    // the beds put it at a height of their own measure there: the ground of
    // another terrace than the place is on, the floor of a hollow, the
    // bottom of a bed. The place's own `top` if no beds are in it.
    [[nodiscard]] std::int32_t bedded_top(const Ground& at, std::int64_t bed_height) const;

    // How high the hollow under the edge of a bed is, from floor to roof,
    // in steps: nothing if there is none.
    [[nodiscard]] std::int32_t hollow_height(const BedEdge& edge) const;

    // Where the valley of a square of land bends: the place on the square's
    // edge that it leaves by, on its way from the square's water to the water
    // of the square that goes to. The column and row may be off the edge of
    // the grid. For a square of sea, where its own place is.
    [[nodiscard]] MapPlace valley_bend(std::int32_t column, std::int32_t row) const;

    // How many sizes of valley there are below the map's own, and how many
    // cells apart the valleys of one are: the map's own for none, and a
    // quarter as far for each size below.
    [[nodiscard]] std::int32_t smaller_sizes() const {
        return fine_;
    }
    [[nodiscard]] std::int32_t apart(std::int32_t size) const;

    // How the land lies at a place, and what is kept of what has been worked
    // out: for the making of the ground only.
    struct Lie;
    struct Tile;

private:
    struct Kept;

    [[nodiscard]] Lie lie(std::uint32_t east, std::uint32_t south, std::int32_t sizes) const;
    [[nodiscard]] Lie valley_floor(std::uint32_t east, std::uint32_t south) const;
    void add_size(Lie& at, std::uint32_t east, std::uint32_t south, std::int32_t size) const;
    void add_beds(Ground& found, std::uint32_t east, std::uint32_t south, std::int64_t sharp,
                  std::int32_t block) const;
    [[nodiscard]] const Tile& tile(std::int32_t size, std::uint32_t column,
                                   std::uint32_t row) const;
    [[nodiscard]] std::shared_ptr<const Tile> make_tile(std::int32_t size, std::uint32_t column,
                                                        std::uint32_t row) const;
    [[nodiscard]] std::shared_ptr<const Tile> make_map_tile(std::uint32_t column,
                                                            std::uint32_t row) const;

    Map map_;
    // The map's squares are two to this many cells across.
    unsigned bits_ = 0;
    std::int32_t fine_ = 0;
    // The spacings of all the sizes of valley added up, in cells, each
    // counted for as much as its valleys are steep, in parts of 256.
    std::int64_t spacings_ = 0;
    // Which land this is, of all there have been.
    std::uint64_t id_ = 0;
    std::unique_ptr<Kept> kept_;
    // For a map whose land is level everywhere, with no ridges and no beds,
    // as world::flattened makes: how high it is, in steps. Nothing of the
    // valleys is worked out for it.
    std::optional<std::int32_t> level_;
};

} // namespace world
