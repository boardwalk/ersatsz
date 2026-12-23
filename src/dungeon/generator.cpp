#include "dungeon/generator.h"

#include "world/pieces.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dungeon {

namespace {

// All measurements are in cells.
constexpr std::int32_t kRampLength = 2 * kFloorCells;
// In floors. Leaves room for a start room three floors high.
constexpr std::int32_t kEntranceBelowTop = 3;
constexpr std::int32_t kTrenchHalfWidth = 4;
constexpr std::int32_t kRockAbove = 4;
constexpr std::int32_t kRockBelow = 8;
// Far enough that the camera stays over the field.
constexpr std::int32_t kRockAround = 56;
constexpr std::int32_t kPlinthHalfWidth = 2;
constexpr std::int32_t kPlinthHeight = 1;
constexpr std::int32_t kExitOffset = 12;
constexpr std::int32_t kDoorThickness = 1;
constexpr std::int32_t kCuttingWall = 4;

constexpr std::uint32_t kLayoutsPerPlan = 24;
constexpr std::uint32_t kRandomPlans = 8;

constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

struct Lattice {
    std::int32_t east = 0;
    std::int32_t south = 0;
    std::int32_t floors = 0;
};

constexpr Lattice get_lattice(const world::Box& envelope) {
    return {
        .east = envelope.size.x / kColumnCells,
        .south = envelope.size.z / kColumnCells,
        .floors = envelope.size.y / kFloorCells,
    };
}

constexpr world::Cell get_entrance_cell(Lattice lattice) {
    return {0, (lattice.floors - kEntranceBelowTop) * kFloorCells,
            ((lattice.south / 2) * kColumnCells) + (kColumnCells / 2)};
}

// A column and a floor of the lattice.
struct Spot {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t floor = 0;
};

constexpr bool is_same_column(Spot a, Spot b) {
    return a.x == b.x && a.z == b.z;
}

constexpr std::int32_t count_columns_between(Spot a, Spot b) {
    const std::int32_t east = a.x > b.x ? a.x - b.x : b.x - a.x;
    const std::int32_t south = a.z > b.z ? a.z - b.z : b.z - a.z;
    return east + south;
}

constexpr Spot get_neighbour(Spot spot, world::Side side) {
    return {
        .x = spot.x + get_direction(side).x,
        .z = spot.z + get_direction(side).z,
        .floor = spot.floor,
    };
}

// One bit for each floor of a column, the lowest first.
using Floors = std::uint32_t;

constexpr Floors make_floors(std::int32_t first, std::int32_t count) {
    return ((1U << static_cast<std::uint32_t>(count)) - 1U) << static_cast<std::uint32_t>(first);
}

// The air of a bend reaches into the floor above.
constexpr Floors get_bend_floors(std::int32_t floor) {
    return make_floors(floor, 2);
}

// The air of a ramp goes from the lower floor to above the upper one. Level
// passages need no more than their bends.
constexpr Floors get_ramp_floors(std::int32_t first, std::int32_t second) {
    return first == second ? 0U : make_floors(std::min(first, second), 3);
}

struct PlacedRoom {
    const RoomDesign* rotated_design = nullptr;
    Spot spot;
    std::vector<bool> used_doorways;
    std::size_t entrance_doorway = kNone;

    [[nodiscard]] const RoomDesign& get_design() const {
        return *rotated_design;
    }
};

struct Route {
    std::size_t from_door = 0;
    std::size_t to_door = 0;
    std::vector<Spot> bends;
};

struct Layout {
    std::vector<PlacedRoom> rooms;
    std::vector<Route> routes;
};

const std::vector<std::array<RoomDesign, 4>>& get_rotated_designs() {
    static const std::vector<std::array<RoomDesign, 4>> designs = [] {
        std::vector<std::array<RoomDesign, 4>> result;
        for (const RoomDesign& design : get_room_designs()) {
            result.push_back({
                rotate_design(design, 0),
                rotate_design(design, 1),
                rotate_design(design, 2),
                rotate_design(design, 3),
            });
        }
        return result;
    }();
    return designs;
}

Spot get_spot(const PlacedRoom& room, const Doorway& doorway) {
    return {
        .x = room.spot.x + (doorway.sill.x / kColumnCells),
        .z = room.spot.z + (doorway.sill.z / kColumnCells),
        .floor = room.spot.floor + (doorway.sill.y / kFloorCells),
    };
}

using Sides = std::array<world::Side, 4>;

// Fits a plan into a lattice. Every floor of a column has at most one owner: a
// room or a bend.
class Fitter {
public:
    Fitter(const Plan& plan, Lattice lattice, chance::Stream& chance)
        : plan_(plan), lattice_(lattice), chance_(chance),
          owners_(static_cast<std::size_t>(lattice.east * lattice.south * lattice.floors),
                  kNobody) {
        layout_.rooms.resize(plan.rooms.size());
        layout_.routes.resize(plan.passages.size());
    }

    std::optional<Layout> find_layout() {
        std::vector<bool> connected(plan_.passages.size(), false);
        if (!put_start_room() || !put_rooms(connected)) {
            return std::nullopt;
        }
        for (std::size_t passage = 0; passage < plan_.passages.size(); ++passage) {
            if (!connected.at(passage) && !connect_rooms(passage)) {
                return std::nullopt;
            }
        }
        return layout_;
    }

private:
    static constexpr std::size_t kNobody = kNone;
    // For each passage.
    static constexpr std::uint32_t kMaxSearchSteps = 20000;

    std::vector<std::size_t> shuffle_indices(std::size_t count) {
        std::vector<std::size_t> order(count);
        std::iota(order.begin(), order.end(), std::size_t{0});
        for (std::size_t last = count; last > 1; --last) {
            std::swap(order.at(last - 1),
                      order.at(chance_.choose_below(static_cast<std::uint32_t>(last))));
        }
        return order;
    }

    Sides shuffle_sides() {
        Sides order = {
            world::Side::East,
            world::Side::South,
            world::Side::West,
            world::Side::North,
        };
        for (std::size_t last = order.size() - 1; last > 0; --last) {
            std::swap(order.at(last),
                      order.at(chance_.choose_below(static_cast<std::uint32_t>(last + 1))));
        }
        return order;
    }

    [[nodiscard]] bool is_on_lattice(Spot spot) const {
        return spot.x >= 0 && spot.x < lattice_.east && spot.z >= 0 && spot.z < lattice_.south;
    }

    [[nodiscard]] std::size_t get_index(Spot spot, std::int32_t floor) const {
        const auto count = [](std::int32_t value) { return static_cast<std::size_t>(value); };
        return (((count(spot.z) * count(lattice_.east)) + count(spot.x)) * count(lattice_.floors)) +
               count(floor);
    }

    [[nodiscard]] std::size_t& get_owner(Spot spot, std::int32_t floor) {
        return owners_.at(get_index(spot, floor));
    }

    [[nodiscard]] std::size_t get_owner(Spot spot, std::int32_t floor) const {
        return owners_.at(get_index(spot, floor));
    }

    [[nodiscard]] bool is_free_for(Spot spot, Floors floors, std::size_t owner) const {
        if (!is_on_lattice(spot) || (floors >> static_cast<std::uint32_t>(lattice_.floors)) != 0) {
            return false;
        }
        for (std::int32_t floor = 0; floor < lattice_.floors; ++floor) {
            const std::size_t current = get_owner(spot, floor);
            if ((floors & (1U << static_cast<std::uint32_t>(floor))) != 0 && current != kNobody &&
                current != owner) {
                return false;
            }
        }
        return true;
    }

    void assign_floors(Spot spot, Floors floors, std::size_t owner) {
        for (std::int32_t floor = 0; floor < lattice_.floors; ++floor) {
            if ((floors & (1U << static_cast<std::uint32_t>(floor))) != 0) {
                get_owner(spot, floor) = owner;
            }
        }
    }

    void release_floors(std::size_t owner) {
        std::ranges::replace(owners_, owner, kNobody);
    }

    // Returns false if the block does not fit there.
    bool reserve_block(const RoomDesign& design, Spot corner, std::size_t owner) {
        if (corner.floor < 0 || corner.floor + design.size.y > lattice_.floors) {
            return false;
        }
        const Floors floors = make_floors(corner.floor, design.size.y);
        const auto each_column = [&](const auto& visit) {
            for (std::int32_t x = 0; x < design.size.x; ++x) {
                for (std::int32_t z = 0; z < design.size.z; ++z) {
                    if (!visit(Spot{.x = corner.x + x, .z = corner.z + z, .floor = corner.floor})) {
                        return false;
                    }
                }
            }
            return true;
        };
        if (!each_column([&](Spot spot) { return is_free_for(spot, floors, kNobody); })) {
            return false;
        }
        return each_column([&](Spot spot) {
            assign_floors(spot, floors, owner);
            return true;
        });
    }

    [[nodiscard]] bool is_suitable(const RoomDesign& design, std::size_t room) const {
        std::size_t doors_needed = room == kStartRoom ? 1 : 0;
        std::size_t drops_needed = 0;
        for (const Passage& passage : plan_.passages) {
            doors_needed += passage.from == room || passage.to == room ? 1 : 0;
            drops_needed += passage.kind == PassageKind::Drop && passage.to == room ? 1 : 0;
        }
        const auto keys_needed = static_cast<std::size_t>(std::ranges::count(plan_.keys, room));
        const auto drop_doorways = static_cast<std::size_t>(std::ranges::count_if(
            design.doorways, [](const Doorway& doorway) { return doorway.takes_drop; }));
        return design.doorways.size() >= doors_needed && drop_doorways >= drops_needed &&
               design.keys.size() >= keys_needed &&
               design.gold_path.empty() == (room != kGoalRoom) &&
               (room != kStartRoom || design.can_be_start);
    }

    // In random order, with all four rotations of each.
    std::vector<const RoomDesign*> find_designs(std::size_t room) {
        std::vector<const RoomDesign*> designs;
        const std::vector<std::array<RoomDesign, 4>>& all = get_rotated_designs();
        for (const std::size_t index : shuffle_indices(all.size())) {
            if (!is_suitable(all.at(index).front(), room)) {
                continue;
            }
            for (const std::size_t quarters : shuffle_indices(4)) {
                designs.push_back(&all.at(index).at(quarters));
            }
        }
        return designs;
    }

    bool put_start_room() {
        const Spot entrance = {
            .x = 0,
            .z = lattice_.south / 2,
            .floor = lattice_.floors - kEntranceBelowTop,
        };
        for (const RoomDesign* design : find_designs(kStartRoom)) {
            for (std::size_t index = 0; index < design->doorways.size(); ++index) {
                const Doorway& doorway = design->doorways.at(index);
                if (doorway.side != world::Side::West || doorway.sill.x >= kColumnCells) {
                    continue;
                }
                PlacedRoom room = {
                    .rotated_design = design,
                    .spot = {},
                    .used_doorways = {},
                    .entrance_doorway = index,
                };
                room.spot = {
                    .x = 0,
                    .z = entrance.z - (doorway.sill.z / kColumnCells),
                    .floor = entrance.floor - (doorway.sill.y / kFloorCells),
                };
                if (reserve_block(*design, room.spot, kStartRoom)) {
                    room.used_doorways.assign(design->doorways.size(), false);
                    room.used_doorways.at(index) = true;
                    layout_.rooms.at(kStartRoom) = std::move(room);
                    return true;
                }
            }
        }
        return false;
    }

    // Sets `connected` for the passages that this settles.
    bool put_rooms(std::vector<bool>& connected) {
        std::vector<bool> placed(plan_.rooms.size(), false);
        placed.at(kStartRoom) = true;
        std::vector<std::size_t> queue = {kStartRoom};
        for (std::size_t head = 0; head < queue.size(); ++head) {
            const std::size_t current = queue.at(head);
            for (std::size_t index = 0; index < plan_.passages.size(); ++index) {
                const Passage& passage = plan_.passages.at(index);
                if (passage.from != current && passage.to != current) {
                    continue;
                }
                const std::size_t next = passage.from == current ? passage.to : passage.from;
                if (placed.at(next)) {
                    continue;
                }
                if (!put_room_beside(next, current, index)) {
                    return false;
                }
                placed.at(next) = true;
                connected.at(index) = true;
                queue.push_back(next);
            }
        }
        return true;
    }

    // Returns the floors to try, best first. Level and down are twice as
    // likely as up.
    std::array<std::int32_t, 3> choose_floors(std::int32_t floor, const Passage& passage,
                                              bool from_placed) {
        if (passage.kind == PassageKind::Drop) {
            const std::int32_t drop_floor = from_placed ? floor - 1 : floor + 1;
            return {drop_floor, drop_floor, drop_floor};
        }
        const std::uint32_t roll = chance_.choose_below(5);
        if (roll < 2) {
            return {floor, floor - 1, floor + 1};
        }
        if (roll < 4) {
            return {floor - 1, floor, floor + 1};
        }
        return {floor + 1, floor, floor - 1};
    }

    bool put_room_beside(std::size_t room, std::size_t placed, std::size_t passage) {
        for (const RoomDesign* design : find_designs(room)) {
            PlacedRoom new_room = {
                .rotated_design = design,
                .spot = {},
                .used_doorways = {},
                .entrance_doorway = kNone,
            };
            new_room.used_doorways.assign(design->doorways.size(), false);
            if (connect_room(new_room, room, placed, passage)) {
                layout_.rooms.at(room) = std::move(new_room);
                return true;
            }
        }
        return false;
    }

    // Finds two doorways that can face each other, and puts the new room
    // there.
    bool connect_room(PlacedRoom& new_room, std::size_t room, std::size_t placed,
                      std::size_t passage_index) {
        const Passage& passage = plan_.passages.at(passage_index);
        PlacedRoom& placed_room = layout_.rooms.at(placed);
        const bool drop = passage.kind == PassageKind::Drop;
        for (const std::size_t placed_door :
             shuffle_indices(placed_room.get_design().doorways.size())) {
            const Doorway& placed_doorway = placed_room.get_design().doorways.at(placed_door);
            if (placed_room.used_doorways.at(placed_door) ||
                (drop && passage.to == placed && !placed_doorway.takes_drop)) {
                continue;
            }
            for (const std::size_t new_door :
                 shuffle_indices(new_room.get_design().doorways.size())) {
                const Doorway& new_doorway = new_room.get_design().doorways.at(new_door);
                if (new_doorway.side != get_opposite_side(placed_doorway.side) ||
                    (drop && passage.to == room && !new_doorway.takes_drop)) {
                    continue;
                }
                if (put_room_at_doorway(new_room, room, new_doorway,
                                        get_spot(placed_room, placed_doorway), placed_doorway.side,
                                        placed, passage)) {
                    placed_room.used_doorways.at(placed_door) = true;
                    new_room.used_doorways.at(new_door) = true;
                    layout_.routes.at(passage_index).from_door =
                        passage.from == room ? new_door : placed_door;
                    layout_.routes.at(passage_index).to_door =
                        passage.from == room ? placed_door : new_door;
                    return true;
                }
            }
        }
        return false;
    }

    bool put_room_at_doorway(PlacedRoom& new_room, std::size_t room, const Doorway& doorway,
                             Spot placed_spot, world::Side side, std::size_t placed,
                             const Passage& passage) {
        const Spot facing = get_neighbour(placed_spot, side);
        for (const std::int32_t floor :
             choose_floors(placed_spot.floor, passage, passage.from == placed)) {
            new_room.spot = {
                .x = facing.x - (doorway.sill.x / kColumnCells),
                .z = facing.z - (doorway.sill.z / kColumnCells),
                .floor = floor - (doorway.sill.y / kFloorCells),
            };
            if (!reserve_block(new_room.get_design(), new_room.spot, room)) {
                continue;
            }
            const Spot doorway_spot = {.x = facing.x, .z = facing.z, .floor = floor};
            const Floors ramp =
                passage.kind == PassageKind::Drop ? 0U : get_ramp_floors(placed_spot.floor, floor);
            if (is_free_for(doorway_spot, ramp, room) && is_free_for(placed_spot, ramp, placed)) {
                assign_floors(doorway_spot, ramp, room);
                assign_floors(placed_spot, ramp, placed);
                return true;
            }
            release_floors(room);
        }
        return false;
    }

    struct PassageEnds {
        std::size_t from = 0; // the first room
        std::size_t to = 0;   // the second room
        Spot start;           // the doorway in the first room
        world::Side start_side = world::Side::East;
        Spot end; // the doorway in the second room
        world::Side end_side = world::Side::East;
        bool is_drop = false;
    };

    // Checks the last part of a passage, from its last bend to the doorway.
    [[nodiscard]] bool can_arrive(const PassageEnds& ends, Spot spot, std::size_t owner) const {
        if (!is_same_column(spot, get_neighbour(ends.end, ends.end_side))) {
            return false;
        }
        if (ends.is_drop) {
            return spot.floor == ends.end.floor + 1;
        }
        const Floors ramp = get_ramp_floors(spot.floor, ends.end.floor);
        return std::abs(spot.floor - ends.end.floor) <= 1 && is_free_for(spot, ramp, owner) &&
               is_free_for(ends.end, ramp, ends.to);
    }

    [[nodiscard]] bool can_bend(const PassageEnds& ends, const std::vector<Spot>& path, Spot next,
                                std::size_t owner, std::int32_t bends_left) const {
        const Spot target = get_neighbour(ends.end, ends.end_side);
        if (!is_on_lattice(next) || next.floor < 0 || next.floor + 2 > lattice_.floors ||
            count_columns_between(next, target) > bends_left - 1) {
            return false;
        }
        // A drop must arrive one floor above the doorway.
        const std::int32_t target_floor = ends.is_drop ? ends.end.floor + 1 : ends.end.floor;
        if (std::abs(target_floor - next.floor) > bends_left - (ends.is_drop ? 1 : 0)) {
            return false;
        }
        // Ramps at the ends need floors in the columns of both doorways, so
        // those count as visited too.
        const bool is_visited =
            is_same_column(next, ends.end) ||
            std::ranges::any_of(path, [next](Spot spot) { return is_same_column(spot, next); });
        const Spot current = path.back();
        const Floors ramp = get_ramp_floors(current.floor, next.floor);
        return !is_visited && is_free_for(next, get_bend_floors(next.floor) | ramp, kNobody) &&
               is_free_for(current, ramp, owner);
    }

    bool connect_rooms(std::size_t index) {
        const Passage& passage = plan_.passages.at(index);
        PlacedRoom& from = layout_.rooms.at(passage.from);
        PlacedRoom& to = layout_.rooms.at(passage.to);
        const bool is_drop = passage.kind == PassageKind::Drop;
        std::uint32_t search_steps = 0;
        for (const std::size_t from_door : shuffle_indices(from.get_design().doorways.size())) {
            for (const std::size_t to_door : shuffle_indices(to.get_design().doorways.size())) {
                const Doorway& from_doorway = from.get_design().doorways.at(from_door);
                const Doorway& to_doorway = to.get_design().doorways.at(to_door);
                if (from.used_doorways.at(from_door) || to.used_doorways.at(to_door) ||
                    (is_drop && !to_doorway.takes_drop)) {
                    continue;
                }
                const PassageEnds ends = {
                    .from = passage.from,
                    .to = passage.to,
                    .start = get_spot(from, from_doorway),
                    .start_side = from_doorway.side,
                    .end = get_spot(to, to_doorway),
                    .end_side = to_doorway.side,
                    .is_drop = is_drop,
                };
                if (connect_doorways(index, ends, search_steps)) {
                    from.used_doorways.at(from_door) = true;
                    to.used_doorways.at(to_door) = true;
                    layout_.routes.at(index).from_door = from_door;
                    layout_.routes.at(index).to_door = to_door;
                    return true;
                }
            }
        }
        return false;
    }

    bool connect_doorways(std::size_t index, const PassageEnds& ends, std::uint32_t& search_steps) {
        const Spot first = get_neighbour(ends.start, ends.start_side);
        const Spot last = get_neighbour(ends.end, ends.end_side);
        if (is_same_column(first, ends.end)) {
            if (ends.end_side != get_opposite_side(ends.start_side) ||
                !can_arrive(ends, ends.start, ends.from)) {
                return false;
            }
            add_route(index, ends, {ends.start});
            return true;
        }
        const std::int32_t min_bends = count_columns_between(first, last) + 1;
        // Extra bends only help in pairs.
        for (std::int32_t bends = min_bends; bends <= min_bends + 6; bends += 2) {
            std::vector<Spot> path = {ends.start};
            if (find_path(ends, path, bends, search_steps)) {
                add_route(index, ends, path);
                return true;
            }
        }
        return false;
    }

    // Searches with backtracking for a path with exactly this many bends.
    bool find_path(const PassageEnds& ends, std::vector<Spot>& path, std::int32_t bends,
                   std::uint32_t& search_steps) {
        // There are 12 ways on from each spot: four sides, each level, up or
        // down.
        struct Choice {
            Sides order{};
            std::uint32_t first_rise = 0;
            std::size_t tried = 0;
        };
        const auto make_choice = [this] {
            return Choice{
                .order = shuffle_sides(),
                .first_rise = chance_.choose_below(3),
                .tried = 0,
            };
        };
        std::vector<Choice> choices = {make_choice()};
        while (!choices.empty() && search_steps < kMaxSearchSteps) {
            search_steps += 1;
            const Spot current = path.back();
            const bool is_at_doorway = path.size() == 1;
            const std::size_t owner = is_at_doorway ? ends.from : kNobody;
            const std::int32_t bends_left = bends - (static_cast<std::int32_t>(path.size()) - 1);
            if (bends_left == 0 && can_arrive(ends, current, owner)) {
                return true;
            }
            Choice& current_choice = choices.back();
            if (bends_left == 0 || current_choice.tried == 12) {
                choices.pop_back();
                path.pop_back();
                continue;
            }
            const world::Side side = current_choice.order.at(current_choice.tried / 3);
            const std::int32_t rise =
                static_cast<std::int32_t>((current_choice.first_rise + current_choice.tried) % 3U) -
                1;
            current_choice.tried += 1;
            Spot next = get_neighbour(current, side);
            next.floor += rise;
            if ((!is_at_doorway || side == ends.start_side) &&
                can_bend(ends, path, next, owner, bends_left)) {
                path.push_back(next);
                choices.push_back(make_choice());
            }
        }
        return false;
    }

    void add_route(std::size_t index, const PassageEnds& ends, const std::vector<Spot>& path) {
        std::vector<std::size_t> owners = {ends.from};
        for (std::size_t i = 1; i < path.size(); ++i) {
            owners.push_back(plan_.rooms.size() + bend_count_);
            bend_count_ += 1;
            assign_floors(path.at(i), get_bend_floors(path.at(i).floor), owners.back());
            layout_.routes.at(index).bends.push_back(path.at(i));
        }
        std::vector<Spot> spots = path;
        spots.push_back(ends.end);
        owners.push_back(ends.to);
        for (std::size_t i = 1; i < spots.size(); ++i) {
            const bool is_drop = ends.is_drop && i + 1 == spots.size();
            const Floors ramp =
                is_drop ? 0U : get_ramp_floors(spots.at(i - 1).floor, spots.at(i).floor);
            assign_floors(spots.at(i - 1), ramp, owners.at(i - 1));
            assign_floors(spots.at(i), ramp, owners.at(i));
        }
    }

    const Plan& plan_;
    Lattice lattice_;
    chance::Stream& chance_;
    Layout layout_;
    std::vector<std::size_t> owners_;
    std::size_t bend_count_ = 0;
};

// Collects hollows and parts, and then fills the rest with rock. Positions are
// relative to `base`.
class LevelBuilder {
public:
    explicit LevelBuilder(world::Cell base) : base_(base) {}

    [[nodiscard]] world::Box get_world_box(const world::Box& box) const {
        return {.low = base_ + box.low, .size = box.size};
    }

    [[nodiscard]] world::Position get_position(world::Cell cell) const {
        return make_position(base_ + cell);
    }

    void add_roofed_space(const std::vector<world::Box>& air) {
        world::Space space;
        for (const world::Box& box : air) {
            space.boxes.push_back(get_world_box(box));
            roofed_hollows_.push_back(box);
        }
        level_.spaces.push_back(std::move(space));
    }

    void add_open_space(const world::Box& hollow) {
        open_hollows_.push_back(hollow);
    }

    void add_part(const RoomPart& part) {
        parts_.push_back(
            make_grid_piece(part.shape, get_world_box(part.box), part.surface, part.high_side));
    }

    // With `inner_block`, the rock around it is made separately, so that it
    // does not depend on the roofed hollows, which must all be inside.
    void fill_with_rock(const world::Box& block,
                        const std::optional<world::Box>& inner_block = std::nullopt,
                        bool has_field = true) {
        finish_open_spaces();
        level_.sky.boxes.push_back(get_air_above(get_world_box(block)));
        std::vector<world::Box> solid;
        if (inner_block) {
            std::vector<world::Box> outside = {*inner_block};
            outside.insert(outside.end(), open_hollows_.begin(), open_hollows_.end());
            solid = remove_hollows({block}, outside);
            const std::vector<world::Box> inside = remove_hollows({*inner_block}, roofed_hollows_);
            solid.insert(solid.end(), inside.begin(), inside.end());
        } else {
            std::vector<world::Box> hollows = roofed_hollows_;
            hollows.insert(hollows.end(), open_hollows_.begin(), open_hollows_.end());
            solid = remove_hollows({block}, hollows);
        }
        const std::int32_t top_height = block.low.y + block.size.y;
        for (const world::Box& rock : solid) {
            const bool grass = has_field && rock.low.y + rock.size.y == top_height;
            level_.pieces.push_back(
                make_grid_piece(world::Shape::Box, get_world_box(rock),
                                grass ? world::Surface::Grass : world::Surface::Stone));
        }
        level_.pieces.insert(level_.pieces.end(), parts_.begin(), parts_.end());
    }

    void finish_without_rock() {
        finish_open_spaces();
        level_.pieces.insert(level_.pieces.end(), parts_.begin(), parts_.end());
    }

    void add_to_circuit(world::Cell feet) {
        level_.circuit.push_back(get_position(feet));
    }

    world::Level& get_level() {
        return level_;
    }

private:
    void finish_open_spaces() {
        for (const world::Box& hollow : open_hollows_) {
            level_.spaces.push_back({.boxes = {get_world_box(hollow)}});
            level_.sky.boxes.push_back(get_world_box(hollow));
        }
        level_.open_space_count = open_hollows_.size();
    }

    [[nodiscard]] static std::vector<world::Box>
    remove_hollows(std::vector<world::Box> solid, const std::vector<world::Box>& hollows) {
        for (const world::Box& hollow : hollows) {
            std::vector<world::Box> remaining;
            for (const world::Box& rock : solid) {
                add_parts_outside(remaining, rock, hollow);
            }
            solid = std::move(remaining);
        }
        return solid;
    }

    world::Cell base_;
    world::Level level_;
    std::vector<world::Box> roofed_hollows_;
    std::vector<world::Box> open_hollows_;
    std::vector<world::Piece> parts_;
};

constexpr world::Box make_plinth(world::Cell middle) {
    return {
        .low = {middle.x - kPlinthHalfWidth, middle.y, middle.z - kPlinthHalfWidth},
        .size = {2 * kPlinthHalfWidth, kPlinthHeight, 2 * kPlinthHalfWidth},
    };
}

void add_room(LevelBuilder& builder, const RoomDesign& design, world::Cell corner) {
    std::vector<world::Box> air;
    air.reserve(design.air.size());
    for (const world::Box& box : design.air) {
        air.push_back({.low = corner + box.low, .size = box.size});
    }
    builder.add_roofed_space(air);
    for (RoomPart part : design.parts) {
        part.box.low = corner + part.box.low;
        builder.add_part(part);
    }
    if (!design.gold_path.empty()) {
        builder.add_part({
            .shape = world::Shape::Box,
            .box = make_plinth(corner + design.gold_path.back()),
            .high_side = world::Side::East,
            .surface = world::Surface::Stone,
        });
    }
}

constexpr world::Cell get_center(Spot spot) {
    return {(spot.x * kColumnCells) + (kColumnCells / 2), spot.floor * kFloorCells,
            (spot.z * kColumnCells) + (kColumnCells / 2)};
}

constexpr world::Box make_bend_box(Spot spot) {
    const world::Cell middle = get_center(spot);
    return {
        .low = {middle.x - kPassageHalfWidth, middle.y, middle.z - kPassageHalfWidth},
        .size = {2 * kPassageHalfWidth, kPassageHeight, 2 * kPassageHalfWidth},
    };
}

void add_cutting(LevelBuilder& builder, const world::Box& envelope, const Cutting& cutting) {
    const world::Cell entrance = get_entrance_cell(get_lattice(envelope));
    const world::Cell origin = envelope.low;
    const std::int32_t ramp_top = cutting.ramp_top - origin.y;
    const std::int32_t highest_wall = *std::ranges::max_element(cutting.wall_tops) - origin.y;
    const std::int32_t west = -cutting.length;
    const std::int32_t bottom = entrance.y - kRockBelow;
    const std::int32_t roof = get_lattice(envelope).floors * kFloorCells;
    const auto add_stone = [&builder](world::Cell low, world::Cell wall_top,
                                      world::Shape shape = world::Shape::Box) {
        builder.add_part({
            .shape = shape,
            .box = {.low = low, .size = wall_top - low},
            .high_side = world::Side::West,
            .surface = world::Surface::Stone,
        });
    };
    builder.add_open_space({
        .low = {west, entrance.y, entrance.z - kTrenchHalfWidth},
        .size = {cutting.length, highest_wall - entrance.y, 2 * kTrenchHalfWidth},
    });
    add_stone({west, entrance.y, entrance.z - kTrenchHalfWidth},
              {0, ramp_top, entrance.z + kTrenchHalfWidth}, world::Shape::Ramp);
    add_stone({west, bottom, entrance.z - kTrenchHalfWidth},
              {0, entrance.y, entrance.z + kTrenchHalfWidth});
    for (std::size_t length = 0; length < cutting.wall_tops.size(); ++length) {
        const std::int32_t length_west = west + (static_cast<std::int32_t>(length) * kCuttingStep);
        const std::int32_t wall_top = cutting.wall_tops.at(length) - origin.y;
        add_stone({length_west, bottom, entrance.z - kTrenchHalfWidth - kCuttingWall},
                  {length_west + kCuttingStep, wall_top, entrance.z - kTrenchHalfWidth});
        add_stone(
            {length_west, bottom, entrance.z + kTrenchHalfWidth},
            {length_west + kCuttingStep, wall_top, entrance.z + kTrenchHalfWidth + kCuttingWall});
    }
    if (cutting.back_top - origin.y > roof) {
        add_stone({0, roof, entrance.z - kTrenchHalfWidth - kCuttingWall},
                  {kCuttingWall, cutting.back_top - origin.y,
                   entrance.z + kTrenchHalfWidth + kCuttingWall});
    }
    const world::Cell exit = cutting.exit - origin;
    builder.add_part({
        .shape = world::Shape::Box,
        .box =
            {
                .low =
                    {
                        exit.x - kPlinthHalfWidth,
                        cutting.plinth_bottom - origin.y,
                        exit.z - kPlinthHalfWidth,
                    },
                .size =
                    {
                        2 * kPlinthHalfWidth,
                        cutting.exit.y - cutting.plinth_bottom,
                        2 * kPlinthHalfWidth,
                    },
            },
        .high_side = world::Side::East,
        .surface = world::Surface::Stone,
    });
}

void check_cutting(const world::Box& envelope, const Cutting& cutting) {
    const world::Cell entrance = envelope.low + get_entrance_cell(get_lattice(envelope));
    const std::int32_t fall = cutting.ramp_top - entrance.y;
    const bool has_walls =
        !cutting.wall_tops.empty() &&
        static_cast<std::int32_t>(cutting.wall_tops.size()) * kCuttingStep == cutting.length &&
        std::ranges::all_of(cutting.wall_tops,
                            [&entrance](std::int32_t wall_top) { return wall_top > entrance.y; });
    if (fall <= 0 || cutting.length < 2 * fall || !has_walls) {
        throw std::invalid_argument("a dungeon's cutting is too short or too steep, or unwalled");
    }
}

// Turns a plan and its layout into a level.
class DungeonBuilder {
public:
    DungeonBuilder(const Plan& plan, const Layout& layout, const world::Box& envelope,
                   const std::optional<Cutting>& cutting)
        : plan_(plan), layout_(layout), envelope_(envelope), lattice_(get_lattice(envelope)),
          cutting_(cutting), builder_(envelope.low) {}

    world::Level build() {
        for (const PlacedRoom& room : layout_.rooms) {
            add_room(builder_, room.get_design(), get_origin(room));
        }
        for (std::size_t passage = 0; passage < plan_.passages.size(); ++passage) {
            add_passage(passage);
        }
        add_locks();
        const PlacedRoom& start = layout_.rooms.at(kStartRoom);
        std::vector<world::Box> entrance_air;
        add_straight_passage(
            get_entrance_cell(lattice_),
            get_cell_in_room(start, start.get_design().doorways.at(start.entrance_doorway).sill),
            false, entrance_air);
        builder_.add_roofed_space(entrance_air);
        if (cutting_) {
            add_cutting_exterior(*cutting_);
        } else {
            add_field();
        }
        return std::move(builder_.get_level());
    }

    void add_field() {
        const world::Cell entrance = get_entrance_cell(lattice_);
        const std::int32_t field = (lattice_.floors * kFloorCells) + kRockAbove;
        const std::int32_t depth = field - entrance.y;
        const world::Box trench = {
            .low = {-2 * depth, entrance.y, entrance.z - kTrenchHalfWidth},
            .size = {2 * depth, depth, 2 * kTrenchHalfWidth},
        };
        builder_.add_open_space(trench);
        builder_.add_part({
            .shape = world::Shape::Ramp,
            .box = trench,
            .high_side = world::Side::West,
            .surface = world::Surface::Stone,
        });

        const world::Cell trench_top = {trench.low.x - 3, field, entrance.z};
        const world::Cell start = trench_top + world::Cell(-9, 0, 0);
        const world::Cell exit = start + world::Cell(0, 0, -kExitOffset);
        add_exit(exit + world::Cell(0, kPlinthHeight, 0), make_plinth(exit));

        const world::Cell low = {trench.low.x - kRockAround, -kRockBelow, -kRockAround};
        const world::Cell high = {envelope_.size.x + kRockAround, field,
                                  envelope_.size.z + kRockAround};
        builder_.fill_with_rock({.low = low, .size = high - low},
                                world::Box{.low = {}, .size = envelope_.size});

        builder_.get_level().start = builder_.get_position(start);
        add_circuit({builder_.get_position(trench_top)}, builder_.get_position(start));
    }

    void add_cutting_exterior(const Cutting& cutting) {
        add_cutting(builder_, envelope_, cutting);
        const world::Cell exit = cutting.exit - envelope_.low;
        add_exit_portal(exit);
        builder_.fill_with_rock({.low = {}, .size = envelope_.size},
                                world::Box{.low = {}, .size = envelope_.size}, false);
        builder_.get_level().start = cutting.approach;
        add_circuit({cutting.approach}, builder_.get_position(exit));
    }

    [[nodiscard]] std::vector<std::array<world::Position, 2>> find_doors() const {
        std::vector<std::array<world::Position, 2>> doors(plan_.keys.size());
        for (std::size_t passage = 0; passage < plan_.passages.size(); ++passage) {
            if (plan_.passages.at(passage).lock != kNoLock) {
                const std::vector<world::Cell> cells = get_cells_along(passage);
                doors.at(plan_.passages.at(passage).lock) = {
                    builder_.get_position(cells.at(0)),
                    builder_.get_position(cells.at(1)),
                };
            }
        }
        return doors;
    }

    [[nodiscard]] std::vector<std::array<world::Position, 2>> find_drops() const {
        std::vector<std::array<world::Position, 2>> drops;
        for (std::size_t passage = 0; passage < plan_.passages.size(); ++passage) {
            if (plan_.passages.at(passage).kind == PassageKind::Drop) {
                const std::vector<world::Cell> cells = get_cells_along(passage);
                drops.push_back({
                    builder_.get_position(cells.at(cells.size() - 2)),
                    builder_.get_position(cells.back()),
                });
            }
        }
        return drops;
    }

    [[nodiscard]] std::vector<std::string_view> get_room_names() const {
        std::vector<std::string_view> names;
        names.reserve(layout_.rooms.size());
        for (const PlacedRoom& room : layout_.rooms) {
            names.push_back(room.get_design().name);
        }
        return names;
    }

private:
    [[nodiscard]] static world::Cell get_origin(const PlacedRoom& room) {
        return {room.spot.x * kColumnCells, room.spot.floor * kFloorCells,
                room.spot.z * kColumnCells};
    }

    [[nodiscard]] static world::Cell get_cell_in_room(const PlacedRoom& room, world::Cell cell) {
        return get_origin(room) + cell;
    }

    // Adds the ramp too, in the middle, if the floors differ. A drop stays on
    // the upper floor.
    void add_straight_passage(world::Cell a, world::Cell b, bool drop,
                              std::vector<world::Box>& air) {
        const bool goes_east = a.z == b.z;
        const bool is_a_first = goes_east ? a.x < b.x : a.z < b.z;
        const world::Cell near = is_a_first ? a : b;
        const world::Cell far = is_a_first ? b : a;
        const std::int32_t from = goes_east ? near.x : near.z;
        const std::int32_t to = goes_east ? far.x : far.z;
        const auto make_section = [&](std::int32_t begin, std::int32_t end, std::int32_t low,
                                      std::int32_t high) {
            const world::Cell from_low = goes_east
                                             ? world::Cell(begin, low, near.z - kPassageHalfWidth)
                                             : world::Cell(near.x - kPassageHalfWidth, low, begin);
            const world::Cell size =
                goes_east ? world::Cell(end - begin, high - low, 2 * kPassageHalfWidth)
                          : world::Cell(2 * kPassageHalfWidth, high - low, end - begin);
            return world::Box{.low = from_low, .size = size};
        };
        if (drop || near.y == far.y) {
            const std::int32_t floor = std::max(near.y, far.y);
            air.push_back(make_section(from, to, floor, floor + kPassageHeight));
            return;
        }
        const std::int32_t ramp_start = from + ((to - from - kRampLength) / 2);
        const std::int32_t low = std::min(near.y, far.y);
        const std::int32_t high = std::max(near.y, far.y);
        if (ramp_start > from) {
            air.push_back(make_section(from, ramp_start, near.y, near.y + kPassageHeight));
        }
        air.push_back(
            make_section(ramp_start, ramp_start + kRampLength, low, high + kPassageHeight));
        if (to > ramp_start + kRampLength) {
            air.push_back(
                make_section(ramp_start + kRampLength, to, far.y, far.y + kPassageHeight));
        }
        const bool is_rising = far.y > near.y;
        const world::Side south_or_east = goes_east ? world::Side::East : world::Side::South;
        const world::Side north_or_west = goes_east ? world::Side::West : world::Side::North;
        builder_.add_part({
            .shape = world::Shape::Ramp,
            .box = make_section(ramp_start, ramp_start + kRampLength, low, high),
            .high_side = is_rising ? south_or_east : north_or_west,
            .surface = world::Surface::Stone,
        });
    }

    [[nodiscard]] world::Cell get_first_sill(std::size_t passage) const {
        const PlacedRoom& room = layout_.rooms.at(plan_.passages.at(passage).from);
        return get_cell_in_room(
            room, room.get_design().doorways.at(layout_.routes.at(passage).from_door).sill);
    }

    [[nodiscard]] world::Cell get_second_sill(std::size_t passage) const {
        const PlacedRoom& room = layout_.rooms.at(plan_.passages.at(passage).to);
        return get_cell_in_room(
            room, room.get_design().doorways.at(layout_.routes.at(passage).to_door).sill);
    }

    void add_passage(std::size_t passage) {
        const std::vector<Spot>& bends = layout_.routes.at(passage).bends;
        const bool is_drop = plan_.passages.at(passage).kind == PassageKind::Drop;
        std::vector<world::Box> air;
        world::Cell from = get_first_sill(passage);
        for (std::size_t i = 0; i <= bends.size(); ++i) {
            if (i == bends.size()) {
                add_straight_passage(from, get_second_sill(passage), is_drop, air);
            } else {
                const world::Cell center = get_center(bends.at(i));
                const world::Cell next =
                    i + 1 < bends.size() ? get_center(bends.at(i + 1)) : get_second_sill(passage);
                add_straight_passage(from, get_bend_edge(center, from), false, air);
                air.push_back(make_bend_box(bends.at(i)));
                from = get_bend_edge(center, next);
            }
        }
        builder_.add_roofed_space(air);
    }

    // The middle of the side of a bend that faces `other`.
    [[nodiscard]] static world::Cell get_bend_edge(world::Cell center, world::Cell other) {
        const auto get_step = [](std::int32_t from, std::int32_t to) {
            if (to == from) {
                return 0;
            }
            return to > from ? kPassageHalfWidth : -kPassageHalfWidth;
        };
        return center + world::Cell(get_step(center.x, other.x), 0, get_step(center.z, other.z));
    }

    // Goes from just inside the first room to just inside the second.
    [[nodiscard]] std::vector<world::Cell> get_cells_along(std::size_t passage) const {
        const Passage& plan = plan_.passages.at(passage);
        const Route& route = layout_.routes.at(passage);
        const PlacedRoom& from = layout_.rooms.at(plan.from);
        const PlacedRoom& to = layout_.rooms.at(plan.to);
        std::vector<world::Cell> cells = {
            get_cell_in_room(from, from.get_design().paths.at(route.from_door).front()),
        };
        for (const Spot bend : route.bends) {
            cells.push_back(get_center(bend));
        }
        cells.push_back(get_cell_in_room(to, to.get_design().paths.at(route.to_door).front()));
        return cells;
    }

    // Gives each key in a room its own place.
    [[nodiscard]] world::Cell get_key_cell(std::size_t key) const {
        const std::size_t room = plan_.keys.at(key);
        const auto keys_before = std::count(
            plan_.keys.begin(), plan_.keys.begin() + static_cast<std::ptrdiff_t>(key), room);
        return get_cell_in_room(layout_.rooms.at(room), layout_.rooms.at(room).get_design().keys.at(
                                                            static_cast<std::size_t>(keys_before)));
    }

    // The door is just outside the first room, where the passage is always
    // level.
    void add_locks() {
        std::vector<world::LevelObject>& objects = builder_.get_level().objects;
        objects.resize(2 * plan_.keys.size());
        for (std::size_t passage = 0; passage < plan_.passages.size(); ++passage) {
            const std::size_t lock = plan_.passages.at(passage).lock;
            if (lock == kNoLock) {
                continue;
            }
            const PlacedRoom& room = layout_.rooms.at(plan_.passages.at(passage).from);
            const world::Side side =
                room.get_design().doorways.at(layout_.routes.at(passage).from_door).side;
            const world::Cell sill = get_first_sill(passage);
            const world::Cell direction = get_direction(side);
            const world::Cell near_corner = sill + world::Cell(direction.z * kPassageHalfWidth, 0,
                                                               direction.x * kPassageHalfWidth);
            const world::Cell far_corner =
                sill +
                world::Cell((direction.x * kDoorThickness) - (direction.z * kPassageHalfWidth),
                            kPassageHeight,
                            (direction.z * kDoorThickness) - (direction.x * kPassageHalfWidth));
            const world::Cell low = {std::min(near_corner.x, far_corner.x), sill.y,
                                     std::min(near_corner.z, far_corner.z)};
            const world::Cell high = {std::max(near_corner.x, far_corner.x), far_corner.y,
                                      std::max(near_corner.z, far_corner.z)};
            const world::Box door = builder_.get_world_box({.low = low, .size = high - low});
            const auto lock_value = static_cast<double>(lock);
            objects.at(2 * lock) = {
                .kind = "key",
                .position = builder_.get_position(get_key_cell(lock)),
                .values = {{"lock", lock_value}},
            };
            objects.at((2 * lock) + 1) = {
                .kind = "door",
                .position = world::make_position(door.low),
                .values = {{"box", world::convert_to_metres(door.size)}, {"lock", lock_value}},
            };
        }
    }

    // Returns the last cell before the plinth, and the top of the plinth.
    [[nodiscard]] std::array<world::Cell, 2> get_gold_approach() const {
        const PlacedRoom& goal = layout_.rooms.at(kGoalRoom);
        const std::vector<world::Cell>& gold_path = goal.get_design().gold_path;
        const world::Cell plinth_top =
            get_cell_in_room(goal, gold_path.back()) + world::Cell(0, kPlinthHeight, 0);
        const world::Cell previous =
            get_cell_in_room(goal, gold_path.size() > 1 ? gold_path.at(gold_path.size() - 2)
                                                        : goal.get_design().hub);
        return {previous, plinth_top};
    }

    void add_exit(world::Cell destination, const world::Box& plinth) {
        builder_.add_part({
            .shape = world::Shape::Box,
            .box = plinth,
            .high_side = world::Side::East,
            .surface = world::Surface::Stone,
        });
        add_exit_portal(destination);
    }

    void add_exit_portal(world::Cell destination) {
        const auto [previous, plinth_top] = get_gold_approach();
        const world::Cell direction = plinth_top - previous;
        builder_.get_level().portals.push_back({
            .position = builder_.get_position(plinth_top),
            .facing =
                std::abs(direction.x) >= std::abs(direction.z) ? std::uint8_t{0} : std::uint8_t{1},
            .to = builder_.get_position(destination),
            .quarter_turns = 0,
        });
    }

    void add_room_to_circuit(const PlacedRoom& room, std::size_t door, bool inwards) {
        const std::vector<world::Cell>& path = room.get_design().paths.at(door);
        if (inwards) {
            for (const world::Cell cell : path) {
                builder_.add_to_circuit(get_cell_in_room(room, cell));
            }
            return;
        }
        for (std::size_t i = path.size() - 1; i > 0; --i) {
            builder_.add_to_circuit(get_cell_in_room(room, path.at(i - 1)));
        }
    }

    // Goes in from `before`, through every passage, and out to `after`.
    void add_circuit(const std::vector<world::Position>& before, const world::Position& after) {
        std::vector<bool> taken_keys(plan_.keys.size(), false);
        const auto visit_keys = [&](std::size_t room) {
            for (std::size_t key = 0; key < plan_.keys.size(); ++key) {
                if (plan_.keys.at(key) == room && !taken_keys.at(key)) {
                    taken_keys.at(key) = true;
                    builder_.add_to_circuit(get_key_cell(key));
                    builder_.add_to_circuit(get_cell_in_room(
                        layout_.rooms.at(room), layout_.rooms.at(room).get_design().hub));
                }
            }
        };
        const PlacedRoom& start = layout_.rooms.at(kStartRoom);
        for (const world::Position& position : before) {
            builder_.get_level().circuit.push_back(position);
        }
        add_room_to_circuit(start, start.entrance_doorway, true);
        visit_keys(kStartRoom);
        for (const Step step : find_tour(plan_)) {
            const Route& route = layout_.routes.at(step.passage);
            const std::size_t room_before = get_room_before(plan_, step);
            const std::size_t room_after = get_room_after(plan_, step);
            add_room_to_circuit(layout_.rooms.at(room_before),
                                step.forwards ? route.from_door : route.to_door, false);
            std::vector<Spot> bends = route.bends;
            if (!step.forwards) {
                std::ranges::reverse(bends);
            }
            for (const Spot bend : bends) {
                builder_.add_to_circuit(get_center(bend));
            }
            add_room_to_circuit(layout_.rooms.at(room_after),
                                step.forwards ? route.to_door : route.from_door, true);
            visit_keys(room_after);
        }
        const PlacedRoom& goal = layout_.rooms.at(kGoalRoom);
        for (std::size_t i = 0; i < goal.get_design().gold_path.size(); ++i) {
            const bool is_last = i + 1 == goal.get_design().gold_path.size();
            builder_.add_to_circuit(get_cell_in_room(goal, goal.get_design().gold_path.at(i)) +
                                    world::Cell(0, is_last ? kPlinthHeight : 0, 0));
        }
        const auto [previous, plinth_top] = get_gold_approach();
        const world::Cell direction = plinth_top - previous;
        const world::Cell beyond =
            std::abs(direction.x) >= std::abs(direction.z)
                ? world::Cell(direction.x < 0 ? -kPlinthHalfWidth : kPlinthHalfWidth, 0, 0)
                : world::Cell(0, 0, direction.z < 0 ? -kPlinthHalfWidth : kPlinthHalfWidth);
        builder_.add_to_circuit(plinth_top + beyond);
        builder_.get_level().positions_to_gold = builder_.get_level().circuit.size();
        builder_.get_level().circuit.push_back(after);
    }

    const Plan& plan_;
    const Layout& layout_;
    world::Box envelope_;
    Lattice lattice_;
    std::optional<Cutting> cutting_;
    LevelBuilder builder_;
};

GeneratedDungeon generate(std::uint64_t seed, const world::Box& envelope,
                          const std::optional<Cutting>& cutting);

// Gives each attempt its own seed.
constexpr std::uint64_t make_seed(std::uint64_t seed, std::uint64_t index) {
    return chance::Stream(chance::Stream(seed).get_next() + index).get_next();
}

// Allows one room for every five places, at two floors to a place.
constexpr std::size_t get_max_rooms(Lattice lattice) {
    const std::int32_t room_slots = lattice.east * lattice.south * (lattice.floors / 2);
    return static_cast<std::size_t>(std::clamp(room_slots / 5, 2, 24));
}

world::Level make_test_level(const RoomDesign& design, world::Cell corner) {
    LevelBuilder builder(corner);
    add_room(builder, design, {});
    const world::Cell margin = {8, 0, 8};
    const world::Cell size = {design.size.x * kColumnCells,
                              (design.size.y * kFloorCells) + kRockAbove,
                              design.size.z * kColumnCells};
    builder.fill_with_rock({
        .low = world::Cell(0, -kRockBelow, 0) - margin,
        .size = size + margin + margin + world::Cell(0, kRockBelow, 0),
    });
    builder.get_level().start = builder.get_position(design.hub);
    builder.add_to_circuit(design.hub);
    for (const std::vector<world::Cell>& path : design.paths) {
        for (std::size_t i = path.size() - 1; i > 0; --i) {
            builder.add_to_circuit(path.at(i - 1));
        }
        for (std::size_t i = 1; i < path.size(); ++i) {
            builder.add_to_circuit(path.at(i));
        }
    }
    for (const world::Cell key : design.keys) {
        builder.add_to_circuit(key);
        builder.add_to_circuit(design.hub);
    }
    for (std::size_t i = 0; i < design.gold_path.size(); ++i) {
        const bool is_last = i + 1 == design.gold_path.size();
        builder.add_to_circuit(design.gold_path.at(i) +
                               world::Cell(0, is_last ? kPlinthHeight : 0, 0));
    }
    builder.get_level().positions_to_gold = builder.get_level().circuit.size();
    return std::move(builder.get_level());
}

} // namespace

world::Position get_entrance(const world::Box& envelope) {
    return make_position(envelope.low + get_entrance_cell(get_lattice(envelope)));
}

world::Box get_cutting_air(const world::Box& envelope, const Cutting& cutting) {
    const world::Cell entrance = envelope.low + get_entrance_cell(get_lattice(envelope));
    const std::int32_t highest_wall =
        cutting.wall_tops.empty() ? entrance.y + 1 : *std::ranges::max_element(cutting.wall_tops);
    return {
        .low = {envelope.low.x - cutting.length, entrance.y, entrance.z - kTrenchHalfWidth},
        .size = {cutting.length, highest_wall - entrance.y, 2 * kTrenchHalfWidth},
    };
}

GeneratedDungeon generate_dungeon(std::uint64_t seed, const world::Box& envelope) {
    return generate(seed, envelope, std::nullopt);
}

GeneratedDungeon generate_dungeon(std::uint64_t seed, const world::Box& envelope,
                                  const Cutting& cutting) {
    check_cutting(envelope, cutting);
    return generate(seed, envelope, cutting);
}

world::Level make_exterior(const world::Box& envelope, const Cutting& cutting) {
    check_cutting(envelope, cutting);
    LevelBuilder builder(envelope.low);
    add_cutting(builder, envelope, cutting);
    builder.finish_without_rock();
    return std::move(builder.get_level());
}

namespace {

GeneratedDungeon generate(std::uint64_t seed, const world::Box& envelope,
                          const std::optional<Cutting>& cutting) {
    const Lattice lattice = get_lattice(envelope);
    if (lattice.east < 2 || lattice.south < 1 || lattice.floors < 5 ||
        lattice.floors > kMaxEnvelopeFloors || lattice.east > kMaxEnvelopeColumns ||
        lattice.south > kMaxEnvelopeColumns) {
        throw std::invalid_argument("an envelope is too small or too big for a dungeon");
    }
    const std::size_t max_rooms = get_max_rooms(lattice);
    const std::size_t min_rooms = std::min<std::size_t>(max_rooms, 3);
    std::uint32_t attempts = 0;
    // Later plans get fewer rooms, down to three. Then the smallest plan is
    // tried until it fits.
    for (std::uint32_t plan_index = 0;; ++plan_index) {
        if (plan_index > kRandomPlans + 64) {
            throw std::logic_error("the smallest plan of a dungeon did not layout_index");
        }
        const std::size_t rooms =
            max_rooms - (((max_rooms - min_rooms) * std::min(plan_index, kRandomPlans - 1)) /
                         (kRandomPlans - 1));
        const Plan plan = plan_index < kRandomPlans
                              ? generate_plan(make_seed(seed, plan_index), rooms)
                              : make_smallest_plan();
        for (std::uint32_t layout_index = 0; layout_index < kLayoutsPerPlan; ++layout_index) {
            attempts += 1;
            chance::Stream chance(make_seed(seed, (1ULL << 32U) + attempts));
            const std::optional<Layout> layout = Fitter(plan, lattice, chance).find_layout();
            if (layout) {
                DungeonBuilder maker(plan, *layout, envelope, cutting);
                world::Level dungeon = maker.build();
                return {
                    .level = std::move(dungeon),
                    .plan = plan,
                    .room_names = maker.get_room_names(),
                    .attempts = attempts,
                    .drops = maker.find_drops(),
                    .doors = maker.find_doors(),
                };
            }
        }
    }
}

} // namespace

std::vector<world::Level> make_design_test_levels(world::Cell low) {
    std::vector<world::Level> levels;
    for (const RoomDesign& design : get_room_designs()) {
        levels.push_back(make_test_level(design, low));
    }
    return levels;
}

} // namespace dungeon
