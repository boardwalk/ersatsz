#pragma once

#include "land/beds.h"
#include "land/map.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace land {

[[nodiscard]] bool can_make_land(const Map& map);

// Makes ground from a map: see docs/land.md. Safe to use from several threads.
class MapLand {
public:
    // Throws unless can_make_land(map).
    explicit MapLand(Map map);
    ~MapLand();
    MapLand(const MapLand&) = delete;
    MapLand& operator=(const MapLand&) = delete;
    MapLand(MapLand&&) = delete;
    MapLand& operator=(MapLand&&) = delete;

    [[nodiscard]] const Map& get_map() const {
        return map_;
    }

    // In steps. Valleys too small for `block` are left at their average
    // height.
    [[nodiscard]] std::int32_t get_height(std::int32_t x, std::int32_t z, std::int32_t block) const;

    struct Ground {
        std::int32_t top = 0;
        // As if the rock were all one kind. `broad` leaves out the smallest
        // valleys and decides where beds still stand.
        std::int32_t smooth = 0;
        std::int32_t broad = 0;
        bool has_beds = false;
        // The depth of a valley's hollow in the wall, in 256ths of a cell.
        std::int32_t alcove = 0;
        std::int64_t bed_smooth = 0;
        std::int32_t bed_strength = 0;
        Terrace terrace;
        // At most the height above the terrace's lower edge.
        std::int64_t above_edge = 0;
    };
    [[nodiscard]] Ground get_ground(std::int32_t x, std::int32_t z, std::int32_t block) const;

    [[nodiscard]] Bedding get_bedding(std::int32_t block) const;

    // The height in steps if the beds put the ground at `bed_height`.
    [[nodiscard]] std::int32_t get_bedded_top(const Ground& at, std::int64_t bed_height) const;

    [[nodiscard]] std::int32_t get_hollow_height(const BedEdge& edge) const;

    // The place where a square's valley crosses its edge.
    [[nodiscard]] MapPlace get_valley_bend(std::int32_t column, std::int32_t row) const;

    [[nodiscard]] std::int32_t count_smaller_sizes() const {
        return smaller_sizes_;
    }
    // In cells between valleys of a size, 0 being the map's own.
    [[nodiscard]] std::int32_t get_spacing(std::int32_t size) const;

    struct Terrain;
    struct Tile;

private:
    struct TileCache;

    [[nodiscard]] Terrain compute_terrain(std::uint32_t east, std::uint32_t south,
                                          std::int32_t sizes) const;
    [[nodiscard]] Terrain compute_valley_floor(std::uint32_t east, std::uint32_t south) const;
    void add_valleys(Terrain& terrain, std::uint32_t east, std::uint32_t south,
                     std::int32_t size) const;
    void add_beds(Ground& found, std::uint32_t east, std::uint32_t south, std::int64_t sharpness,
                  std::int32_t block) const;
    [[nodiscard]] const Tile& get_tile(std::int32_t size, std::uint32_t column,
                                       std::uint32_t row) const;
    [[nodiscard]] std::shared_ptr<const Tile> make_tile(std::int32_t size, std::uint32_t column,
                                                        std::uint32_t row) const;
    [[nodiscard]] std::shared_ptr<const Tile> make_map_tile(std::uint32_t column,
                                                            std::uint32_t row) const;

    Map map_;
    // A square of the map is two to this many cells across.
    unsigned square_bits_ = 0;
    std::int32_t smaller_sizes_ = 0;
    // Weighted by the steepness of each size.
    std::int64_t spacing_sum_ = 0;
    // Keeps the tiles each thread remembers apart by land.
    std::uint64_t id_ = 0;
    std::unique_ptr<TileCache> tile_cache_;
    // Set for a map that is level everywhere.
    std::optional<std::int32_t> flat_height_;
};

} // namespace land
