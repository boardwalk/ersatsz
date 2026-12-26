#pragma once

#include "abilities.h"
#include "dungeon/generator.h"
#include "solids.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <ranges>
#include <span>
#include <vector>

// Every place in a dungeon where a character can stand, and every way to move from
// one to another. docs/measuring-dungeons.md explains the rules.
namespace measure {

using SpotIndex = std::uint32_t;
// A bit for each key that the player had, then for each barred door that is open, and
// then for each chest taken. Opening a door from behind counts as having its keys.
using Marks = std::uint32_t;
// A bit for each baddie.
using Baddies = std::uint64_t;

// The corner between four cells, so a body has half a metre around it.
struct Spot {
    std::int32_t x = 0; // cells from the envelope's lowest corner
    std::int32_t z = 0;
    float height = 0.0F;     // cells
    std::int32_t space = -1; // the room or passage, in the order of the level
    std::int32_t door = -1;  // for spots in a doorway that has a door
    Marks gives = 0;         // for spots beside a key or a chest
    bool is_exit = false;
    Baddies danger = 0; // those that see it and can walk up to it
    Baddies above = 0;  // those that can be shot from here, but not walk up to it
};

struct Move {
    SpotIndex to = 0;
    float seconds = 0.0F;
    // For jumps, the ticks in which a press works. Otherwise 0.
    float window = 0.0F;
    Marks needs = 0;
    Marks gives = 0;
    bool is_fall = false;
    // For jumps, true if missing it can end in a pit.
    bool is_deadly = false;
};

// A key or a chest.
struct Gift {
    world::Vec3 place; // in cells from the envelope's lowest corner
    Marks mark = 0;
    bool is_carried = false; // by a baddie
};

struct Map {
    world::Cell base; // the envelope's lowest corner
    world::Cell size;
    Solids solids;
    std::vector<Spot> spots;
    // The moves from spot i are those from first_move[i] to first_move[i + 1].
    std::vector<Move> moves;
    std::vector<std::size_t> first_move;
    // The spots at a corner are next to each other. Corners go from west to east, and
    // then from north to south.
    std::vector<SpotIndex> first_spot;
    std::vector<Gift> gifts;
    SpotIndex start = 0;
    world::Vec3 exit_facing;
    std::size_t room_count = 0;
    std::size_t space_count = 0;
    std::size_t door_count = 0;
    std::size_t door_mark_count = 0; // keys and barred doors
    std::vector<Marks> door_marks;   // those that open each door
    std::size_t chest_count = 0;
    std::size_t baddie_count = 0;

    [[nodiscard]] std::span<const Move> get_moves(SpotIndex from) const {
        return std::span(moves).subspan(first_move.at(from),
                                        first_move.at(from + 1) - first_move.at(from));
    }
    [[nodiscard]] Marks get_door_marks() const {
        return static_cast<Marks>((1U << door_mark_count) - 1U);
    }
    [[nodiscard]] Marks get_all_marks() const {
        return static_cast<Marks>((1U << (door_mark_count + chest_count)) - 1U);
    }
    [[nodiscard]] world::Position get_position(SpotIndex spot) const;
    // Returns the spots above and below each other at a corner.
    [[nodiscard]] std::ranges::iota_view<SpotIndex, SpotIndex> get_spots_at(std::int32_t x,
                                                                            std::int32_t z) const;
};

// Throws if the dungeon has more doors, chests or baddies than fit in the marks.
[[nodiscard]] Map make_map(const dungeon::GeneratedDungeon& made, const world::Box& envelope,
                           const Abilities& abilities);

} // namespace measure
