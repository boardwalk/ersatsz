#include "dungeon/layout.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace dungeon {

namespace {

// Starting over is faster than trying every way to go on from a bad start.
constexpr std::uint32_t kPlacementsPerLayout = 20;

constexpr bool is_same_column(Spot a, Spot b) {
    return a.x == b.x && a.z == b.z;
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

using Sides = std::array<world::Side, 4>;

// Fits a plan into a lattice, room by room. Every floor of a column has at most
// one owner: a room or a bend.
class Fitter {
public:
    Fitter(const Plan& plan, Lattice lattice, chance::Stream& chance)
        : plan_(plan), lattice_(lattice), chance_(chance) {
        state_.owners.resize(static_cast<std::size_t>(lattice.east) *
                                 static_cast<std::size_t>(lattice.south) *
                                 static_cast<std::size_t>(lattice.floors),
                             kNobody);
        state_.layout.rooms.resize(plan.rooms.size());
        state_.layout.routes.resize(plan.passages.size());
    }

    // Takes back the last room when the next one fits nowhere.
    std::optional<Layout> find_layout() {
        if (!put_start_room()) {
            return std::nullopt;
        }
        const std::vector<Stage> stages = find_stages();
        const auto make_choice = [&](const Stage& stage) {
            return Choice{.options = find_options(stage), .tried = 0, .before = state_};
        };
        std::vector<Choice> choices = {make_choice(stages.front())};
        std::uint32_t placements = 0;
        while (!choices.empty() && placements < kPlacementsPerLayout) {
            Choice& choice = choices.back();
            state_ = choice.before;
            if (choice.tried == choice.options.size()) {
                choices.pop_back();
                continue;
            }
            const Option& option = choice.options.at(choice.tried);
            choice.tried += 1;
            const std::span<const Stage> rest = std::span(stages).subspan(choices.size());
            const Stage& stage = stages.at(choices.size() - 1);
            if (!put_room(stage, option)) {
                continue;
            }
            placements += 1;
            if (!std::ranges::all_of(stage.loops,
                                     [&](std::size_t loop) { return connect_rooms(loop); }) ||
                !has_ways_on(rest)) {
                continue;
            }
            if (rest.empty()) {
                return state_.layout;
            }
            choices.push_back(make_choice(rest.front()));
        }
        return std::nullopt;
    }

private:
    static constexpr std::size_t kNobody = kNone;

    struct State {
        Layout layout;
        std::vector<std::size_t> owners;
        std::size_t bend_count = 0;
    };

    // A room to put beside one that is already there.
    struct Stage {
        std::size_t room = 0;
        std::size_t neighbour = 0;
        std::size_t passage = 0;
        // The other passages that have both their rooms from now on.
        std::vector<std::size_t> loops;
    };

    // One way to put a room there. It may not fit.
    struct Option {
        const RoomDesign* rotated_design = nullptr;
        std::size_t doorway = 0;
        std::size_t neighbour_doorway = 0;
        std::int32_t floor = 0; // of the doorway
    };

    struct Choice {
        std::vector<Option> options;
        std::size_t tried = 0;
        State before;
    };

    // Outwards from the start.
    [[nodiscard]] std::vector<Stage> find_stages() const {
        std::vector<Stage> stages;
        std::vector<bool> placed(plan_.rooms.size(), false);
        std::vector<bool> settled(plan_.passages.size(), false);
        placed.at(kStartRoom) = true;
        std::vector<std::size_t> queue = {kStartRoom};
        for (std::size_t head = 0; head < queue.size(); ++head) {
            const std::size_t current = queue.at(head);
            for (std::size_t index = 0; index < plan_.passages.size(); ++index) {
                const Passage& passage = plan_.passages.at(index);
                const std::size_t next = passage.from == current ? passage.to : passage.from;
                if ((passage.from != current && passage.to != current) || placed.at(next)) {
                    continue;
                }
                placed.at(next) = true;
                settled.at(index) = true;
                queue.push_back(next);
                stages.push_back({
                    .room = next,
                    .neighbour = current,
                    .passage = index,
                    .loops = take_loops(placed, settled),
                });
            }
        }
        return stages;
    }

    [[nodiscard]] std::vector<std::size_t> take_loops(const std::vector<bool>& placed,
                                                      std::vector<bool>& settled) const {
        std::vector<std::size_t> loops;
        for (std::size_t index = 0; index < plan_.passages.size(); ++index) {
            const Passage& passage = plan_.passages.at(index);
            if (!settled.at(index) && placed.at(passage.from) && placed.at(passage.to)) {
                settled.at(index) = true;
                loops.push_back(index);
            }
        }
        return loops;
    }

    std::vector<std::size_t> shuffle_indices(std::size_t count) {
        std::vector<std::size_t> order(count);
        std::ranges::iota(order, std::size_t{0});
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
        return state_.owners.at(get_index(spot, floor));
    }

    [[nodiscard]] std::size_t get_owner(Spot spot, std::int32_t floor) const {
        return state_.owners.at(get_index(spot, floor));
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
                    state_.layout.rooms.at(kStartRoom) = std::move(room);
                    return true;
                }
            }
        }
        return false;
    }

    // Returns the floors to try, best first. Level and down are twice as
    // likely as up.
    std::vector<std::int32_t> choose_floors(std::int32_t floor, const Stage& stage) {
        const Passage& passage = plan_.passages.at(stage.passage);
        if (passage.kind == PassageKind::Drop) {
            return {passage.from == stage.neighbour ? floor - 1 : floor + 1};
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

    // Pairs the doorways that can face each other.
    std::vector<Option> find_options(const Stage& stage) {
        const Passage& passage = plan_.passages.at(stage.passage);
        const bool is_drop = passage.kind == PassageKind::Drop;
        const PlacedRoom& neighbour = state_.layout.rooms.at(stage.neighbour);
        std::vector<Option> options;
        for (const RoomDesign* design : find_designs(stage.room)) {
            for (const std::size_t open :
                 find_open_doorways(neighbour, is_drop && passage.to == stage.neighbour)) {
                const Doorway& open_doorway = neighbour.get_design().doorways.at(open);
                for (const std::size_t index : shuffle_indices(design->doorways.size())) {
                    const Doorway& doorway = design->doorways.at(index);
                    if (doorway.side != get_opposite_side(open_doorway.side) ||
                        (is_drop && passage.to == stage.room && !doorway.takes_drop)) {
                        continue;
                    }
                    for (const std::int32_t floor :
                         choose_floors(get_spot(neighbour, open_doorway).floor, stage)) {
                        options.push_back({
                            .rotated_design = design,
                            .doorway = index,
                            .neighbour_doorway = open,
                            .floor = floor,
                        });
                    }
                }
            }
        }
        return options;
    }

    // In random order.
    std::vector<std::size_t> find_open_doorways(const PlacedRoom& room, bool for_drop) {
        std::vector<std::size_t> open = shuffle_indices(room.get_design().doorways.size());
        std::erase_if(open, [&](std::size_t index) {
            return room.used_doorways.at(index) ||
                   (for_drop && !room.get_design().doorways.at(index).takes_drop);
        });
        return open;
    }

    // Returns false if the room or the ramp to it does not fit.
    bool put_room(const Stage& stage, const Option& option) {
        const Passage& passage = plan_.passages.at(stage.passage);
        PlacedRoom& neighbour = state_.layout.rooms.at(stage.neighbour);
        const RoomDesign& design = *option.rotated_design;
        const Doorway& doorway = design.doorways.at(option.doorway);
        const Doorway& other = neighbour.get_design().doorways.at(option.neighbour_doorway);
        const Spot start = get_spot(neighbour, other);
        Spot end = get_neighbour(start, other.side);
        end.floor = option.floor;
        const Spot corner = {
            .x = end.x - (doorway.sill.x / kColumnCells),
            .z = end.z - (doorway.sill.z / kColumnCells),
            .floor = end.floor - (doorway.sill.y / kFloorCells),
        };
        const Floors ramp =
            passage.kind == PassageKind::Drop ? 0U : get_ramp_floors(start.floor, end.floor);
        if (!reserve_block(design, corner, stage.room) || !is_free_for(end, ramp, stage.room) ||
            !is_free_for(start, ramp, stage.neighbour)) {
            return false;
        }
        assign_floors(end, ramp, stage.room);
        assign_floors(start, ramp, stage.neighbour);
        PlacedRoom room = {
            .rotated_design = &design,
            .spot = corner,
            .used_doorways = std::vector<bool>(design.doorways.size(), false),
            .entrance_doorway = kNone,
        };
        room.used_doorways.at(option.doorway) = true;
        neighbour.used_doorways.at(option.neighbour_doorway) = true;
        const bool is_outward = passage.to == stage.room;
        state_.layout.routes.at(stage.passage) = {
            .from_door = is_outward ? option.neighbour_doorway : option.doorway,
            .to_door = is_outward ? option.doorway : option.neighbour_doorway,
            .bends = {},
        };
        state_.layout.rooms.at(stage.room) = std::move(room);
        return true;
    }

    // Returns false if a room has fewer doorways with space in front of them
    // than passages that are still to come.
    [[nodiscard]] bool has_ways_on(std::span<const Stage> rest) const {
        std::vector<std::size_t> needed(plan_.rooms.size(), 0);
        const auto count_ends = [&](std::size_t index) {
            needed.at(plan_.passages.at(index).from) += 1;
            needed.at(plan_.passages.at(index).to) += 1;
        };
        for (const Stage& stage : rest) {
            count_ends(stage.passage);
            std::ranges::for_each(stage.loops, count_ends);
        }
        for (std::size_t index = 0; index < needed.size(); ++index) {
            const PlacedRoom& room = state_.layout.rooms.at(index);
            if (room.rotated_design != nullptr && count_ways_on(room, index) < needed.at(index)) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] std::size_t count_ways_on(const PlacedRoom& room, std::size_t owner) const {
        std::size_t count = 0;
        for (std::size_t index = 0; index < room.used_doorways.size(); ++index) {
            const Doorway& doorway = room.get_design().doorways.at(index);
            const Spot spot = get_spot(room, doorway);
            const bool has_space = std::ranges::any_of(kRises, [&](std::int32_t rise) {
                return can_bend(spot, owner, doorway.side, rise);
            });
            count += !room.used_doorways.at(index) && has_space ? 1 : 0;
        }
        return count;
    }

    static constexpr std::array<std::int32_t, 3> kRises = {0, -1, 1};

    // Checks if a passage can go from a spot to a bend in the next column.
    [[nodiscard]] bool can_bend(Spot from, std::size_t owner, world::Side side,
                                std::int32_t rise) const {
        Spot next = get_neighbour(from, side);
        next.floor += rise;
        if (next.floor < 0 || next.floor + 2 > lattice_.floors) {
            return false;
        }
        const Floors ramp = get_ramp_floors(from.floor, next.floor);
        return is_free_for(next, get_bend_floors(next.floor) | ramp, kNobody) &&
               is_free_for(from, ramp, owner);
    }

    // A place that a passage can get to: one of the first room's doorways, or a
    // bend.
    struct Reached {
        Spot spot;
        world::Side side = world::Side::East; // the way it goes, or came
        std::size_t previous = kNone;
        std::size_t from_door = 0;
    };

    struct End {
        std::size_t door = 0;
        Spot spot;
        world::Side side = world::Side::East;
    };

    [[nodiscard]] static bool is_column_used(const std::vector<Reached>& reached, std::size_t last,
                                             Spot spot) {
        for (std::size_t at = last; at != kNone; at = reached.at(at).previous) {
            if (is_same_column(reached.at(at).spot, spot)) {
                return true;
            }
        }
        return false;
    }

    // Checks the last part of a passage, from its last bend to the doorway.
    [[nodiscard]] bool can_arrive(const Passage& passage, const std::vector<Reached>& reached,
                                  std::size_t last, const End& end) const {
        const Reached& from = reached.at(last);
        const bool is_at_doorway = from.previous == kNone;
        if (!is_same_column(from.spot, get_neighbour(end.spot, end.side)) ||
            (is_at_doorway && from.side != get_opposite_side(end.side)) ||
            is_column_used(reached, last, end.spot)) {
            return false;
        }
        if (passage.kind == PassageKind::Drop) {
            return from.spot.floor == end.spot.floor + 1;
        }
        const Floors ramp = get_ramp_floors(from.spot.floor, end.spot.floor);
        return std::abs(from.spot.floor - end.spot.floor) <= 1 &&
               is_free_for(from.spot, ramp, is_at_doorway ? passage.from : kNobody) &&
               is_free_for(end.spot, ramp, passage.to);
    }

    // Finds a route with as few bends as possible, from all open doorways of
    // the first room at once.
    bool connect_rooms(std::size_t index) {
        const Passage& passage = plan_.passages.at(index);
        const PlacedRoom& from = state_.layout.rooms.at(passage.from);
        const PlacedRoom& to = state_.layout.rooms.at(passage.to);
        std::vector<Reached> reached;
        for (const std::size_t door : find_open_doorways(from, false)) {
            const Doorway& doorway = from.get_design().doorways.at(door);
            reached.push_back({
                .spot = get_spot(from, doorway),
                .side = doorway.side,
                .previous = kNone,
                .from_door = door,
            });
        }
        std::vector<End> ends;
        for (const std::size_t door : find_open_doorways(to, passage.kind == PassageKind::Drop)) {
            const Doorway& doorway = to.get_design().doorways.at(door);
            ends.push_back({.door = door, .spot = get_spot(to, doorway), .side = doorway.side});
        }
        const Sides sides = shuffle_sides();
        std::vector<bool> seen(state_.owners.size(), false);
        for (std::size_t head = 0; head < reached.size(); ++head) {
            const auto end = std::ranges::find_if(
                ends, [&](const End& each) { return can_arrive(passage, reached, head, each); });
            if (end != ends.end()) {
                add_route(index, reached, head, *end);
                return true;
            }
            add_bends(passage, reached, seen, head, sides);
        }
        return false;
    }

    // Adds the bends that a passage can get to next.
    void add_bends(const Passage& passage, std::vector<Reached>& reached, std::vector<bool>& seen,
                   std::size_t head, const Sides& sides) const {
        const Reached from = reached.at(head);
        const bool is_at_doorway = from.previous == kNone;
        const std::size_t owner = is_at_doorway ? passage.from : kNobody;
        for (const world::Side side : sides) {
            if ((is_at_doorway && side != from.side) ||
                is_column_used(reached, head, get_neighbour(from.spot, side))) {
                continue;
            }
            for (const std::int32_t rise : kRises) {
                Spot next = get_neighbour(from.spot, side);
                next.floor += rise;
                if (!can_bend(from.spot, owner, side, rise) ||
                    seen.at(get_index(next, next.floor))) {
                    continue;
                }
                seen.at(get_index(next, next.floor)) = true;
                reached.push_back({
                    .spot = next,
                    .side = side,
                    .previous = head,
                    .from_door = from.from_door,
                });
            }
        }
    }

    void add_route(std::size_t index, const std::vector<Reached>& reached, std::size_t last,
                   const End& end) {
        const Passage& passage = plan_.passages.at(index);
        std::vector<Spot> spots = {end.spot};
        for (std::size_t at = last; at != kNone; at = reached.at(at).previous) {
            spots.push_back(reached.at(at).spot);
        }
        std::ranges::reverse(spots);
        Route& route = state_.layout.routes.at(index);
        route = {.from_door = reached.at(last).from_door, .to_door = end.door, .bends = {}};
        state_.layout.rooms.at(passage.from).used_doorways.at(route.from_door) = true;
        state_.layout.rooms.at(passage.to).used_doorways.at(route.to_door) = true;
        std::vector<std::size_t> owners = {passage.from};
        for (std::size_t i = 1; i + 1 < spots.size(); ++i) {
            owners.push_back(plan_.rooms.size() + state_.bend_count);
            state_.bend_count += 1;
            assign_floors(spots.at(i), get_bend_floors(spots.at(i).floor), owners.back());
            route.bends.push_back(spots.at(i));
        }
        owners.push_back(passage.to);
        for (std::size_t i = 1; i < spots.size(); ++i) {
            const bool is_drop = passage.kind == PassageKind::Drop && i + 1 == spots.size();
            const Floors ramp =
                is_drop ? 0U : get_ramp_floors(spots.at(i - 1).floor, spots.at(i).floor);
            assign_floors(spots.at(i - 1), ramp, owners.at(i - 1));
            assign_floors(spots.at(i), ramp, owners.at(i));
        }
    }

    const Plan& plan_;
    Lattice lattice_;
    chance::Stream& chance_;
    State state_;
};

} // namespace

Spot get_spot(const PlacedRoom& room, const Doorway& doorway) {
    return {
        .x = room.spot.x + (doorway.sill.x / kColumnCells),
        .z = room.spot.z + (doorway.sill.z / kColumnCells),
        .floor = room.spot.floor + (doorway.sill.y / kFloorCells),
    };
}

std::optional<Layout> find_layout(const Plan& plan, Lattice lattice, chance::Stream& chance) {
    return Fitter(plan, lattice, chance).find_layout();
}

} // namespace dungeon
