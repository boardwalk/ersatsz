#include "dungeon/made.h"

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

// Everything here is in cells, of half a metre.

constexpr std::int32_t kPitch = kColumnCells;
constexpr std::int32_t kStorey = kFloorCells;
constexpr std::int32_t kWayReach = kPassageReach;
constexpr std::int32_t kWayHigh = kPassageHigh;
// A ramp from one floor to the next is this long: one up for two along.
constexpr std::int32_t kRampRun = 2 * kStorey;
// The way in comes to the floor this many below the top of the lattice,
// which leaves room over it for a room three floors high.
constexpr std::int32_t kMouthBelowTop = 3;
// The trench down to the way in is this far across from its middle to its
// wall.
constexpr std::int32_t kTrenchReach = 4;
// Rock over the envelope, under it, and round the outside: far enough that
// a camera circling a player who is anywhere inside stays over the field.
constexpr std::int32_t kRoof = 4;
constexpr std::int32_t kFooting = 8;
constexpr std::int32_t kMargin = 56;
// Where the gold was, there is a slab of stone this far across from its
// middle, and this high, low enough to be walked onto, with the doorway of
// the way out standing across it. Where the way out leads is this far to the
// north of where a player starts.
constexpr std::int32_t kGoldReach = 2;
constexpr std::int32_t kGoldHigh = 1;
constexpr std::int32_t kOutAside = 12;
// A door is this thick.
constexpr std::int32_t kDoorThick = 1;
// The walls of a cutting are this thick.
constexpr std::int32_t kCuttingWall = 4;

// How many layouts are tried for a plan, and how many plans.
constexpr std::uint32_t kFitsPerPlan = 24;
constexpr std::uint32_t kPlans = 8;

constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

// How many columns and floors an envelope holds.
struct Lattice {
    std::int32_t east = 0;
    std::int32_t south = 0;
    std::int32_t floors = 0;
};

constexpr Lattice lattice_of(const world::Box& envelope) {
    return {
        .east = envelope.size.x / kPitch,
        .south = envelope.size.z / kPitch,
        .floors = envelope.size.y / kStorey,
    };
}

// Where the way in comes through the west face of a lattice, measured from
// the envelope's lowest north-west corner.
constexpr world::Cell mouth_of(Lattice lattice) {
    return {0, (lattice.floors - kMouthBelowTop) * kStorey,
            ((lattice.south / 2) * kPitch) + (kPitch / 2)};
}

// A column and a floor.
struct Spot {
    std::int32_t x = 0;
    std::int32_t z = 0;
    std::int32_t storey = 0;
};

constexpr bool same_column(Spot a, Spot b) {
    return a.x == b.x && a.z == b.z;
}

constexpr std::int32_t columns_between(Spot a, Spot b) {
    const std::int32_t x = a.x > b.x ? a.x - b.x : b.x - a.x;
    const std::int32_t z = a.z > b.z ? a.z - b.z : b.z - a.z;
    return x + z;
}

constexpr Spot beside(Spot spot, world::Side side) {
    return {.x = spot.x + toward(side).x, .z = spot.z + toward(side).z, .storey = spot.storey};
}

// Some of the floors of a column: a bit for each, the lowest floor's the
// lowest.
using Floors = std::uint32_t;

// So many floors of a column, from one upwards.
constexpr Floors floors_from(std::int32_t storey, std::int32_t count) {
    return ((1U << static_cast<std::uint32_t>(count)) - 1U) << static_cast<std::uint32_t>(storey);
}

// The floors the bend of a passage takes up: its own and the one above,
// which its roof reaches into and whose floor it must not come through.
constexpr Floors floors_of_bend(std::int32_t storey) {
    return floors_from(storey, 2);
}

// The floors that a passage between doorways or bends on two floors takes
// up in both their columns: none of its own if they are level, since it is
// no higher than a bend. If they are not, it has a ramp, whose air goes from
// the lower floor to over the higher one.
constexpr Floors floors_of_ramp(std::int32_t one, std::int32_t other) {
    return one == other ? 0U : floors_from(std::min(one, other), 3);
}

// A room of a plan, placed: its piece, turned as it is to stand, where the
// north-west column and lowest floor of the piece's block are, which of its
// doorways are spoken for, and which of them is the way in, in the start.
struct Room {
    // One of the turned pieces, which are kept for good.
    const RoomPiece* turned = nullptr;
    Spot at;
    std::vector<bool> used;
    std::size_t mouth = kNone;

    [[nodiscard]] const RoomPiece& piece() const {
        return *turned;
    }
};

// A way of a plan, led: which doorway of its first room it leaves by, which
// of its second it comes to, and the bends of its passage between.
struct Route {
    std::size_t from_door = 0;
    std::size_t to_door = 0;
    std::vector<Spot> bends;
};

// Where everything of a plan is.
struct Layout {
    std::vector<Room> rooms;
    std::vector<Route> ways;
};

// Every piece turned each of the four ways, made once and kept.
const std::vector<std::array<RoomPiece, 4>>& turned_pieces() {
    static const std::vector<std::array<RoomPiece, 4>> pieces = [] {
        std::vector<std::array<RoomPiece, 4>> every;
        for (const RoomPiece& piece : room_pieces()) {
            every.push_back(
                {turned(piece, 0), turned(piece, 1), turned(piece, 2), turned(piece, 3)});
        }
        return every;
    }();
    return pieces;
}

// The column and floor a doorway of a placed room is in.
Spot spot_of(const Room& room, const Doorway& doorway) {
    return {
        .x = room.at.x + (doorway.sill.x / kPitch),
        .z = room.at.z + (doorway.sill.z / kPitch),
        .storey = room.at.storey + (doorway.sill.y / kStorey),
    };
}

using Sides = std::array<world::Side, 4>;

// Fits a plan into a lattice. What is kept track of is which floors of each
// column are taken, and by what. A room takes the floors of its piece's
// block to itself, a bend its own and the one above, and a ramp three, in
// both the columns it is in, for whatever is at that end of it; whatever
// else comes to a column has to keep to other floors.
class Fitter {
public:
    Fitter(const Plan& plan, Lattice lattice, chance::Stream& chance)
        : plan_(plan), lattice_(lattice), chance_(chance),
          taken_(static_cast<std::size_t>(lattice.east * lattice.south * lattice.floors), kNobody) {
        layout_.rooms.resize(plan.rooms.size());
        layout_.ways.resize(plan.ways.size());
    }

    std::optional<Layout> fit() {
        std::vector<bool> joined(plan_.ways.size(), false);
        if (!place_start() || !place_rooms(joined)) {
            return std::nullopt;
        }
        for (std::size_t way = 0; way < plan_.ways.size(); ++way) {
            if (!joined.at(way) && !lead(way)) {
                return std::nullopt;
            }
        }
        return layout_;
    }

private:
    // Whose a floor is that is nobody's. As an owner it stands for something
    // not yet kept, which owns nothing.
    static constexpr std::size_t kNobody = kNone;
    // How much looking for a passage is done before a way is given up.
    static constexpr std::uint32_t kMostLooks = 20000;

    // The numbers up to one less than `count`, in an order chosen by chance.
    std::vector<std::size_t> any_order(std::size_t count) {
        std::vector<std::size_t> order(count);
        std::iota(order.begin(), order.end(), std::size_t{0});
        for (std::size_t last = count; last > 1; --last) {
            std::swap(order.at(last - 1),
                      order.at(chance_.below(static_cast<std::uint32_t>(last))));
        }
        return order;
    }

    // The four ways to go from a column, in an order chosen by chance.
    Sides sides() {
        Sides order = {
            world::Side::East,
            world::Side::South,
            world::Side::West,
            world::Side::North,
        };
        for (std::size_t last = order.size() - 1; last > 0; --last) {
            std::swap(order.at(last),
                      order.at(chance_.below(static_cast<std::uint32_t>(last + 1))));
        }
        return order;
    }

    [[nodiscard]] bool on_lattice(Spot spot) const {
        return spot.x >= 0 && spot.x < lattice_.east && spot.z >= 0 && spot.z < lattice_.south;
    }

    // Which of the notes kept is that of a floor of a column.
    [[nodiscard]] std::size_t note_of(Spot spot, std::int32_t floor) const {
        const auto count = [](std::int32_t value) { return static_cast<std::size_t>(value); };
        return (((count(spot.z) * count(lattice_.east)) + count(spot.x)) * count(lattice_.floors)) +
               count(floor);
    }

    [[nodiscard]] std::size_t& whose(Spot spot, std::int32_t floor) {
        return taken_.at(note_of(spot, floor));
    }

    [[nodiscard]] std::size_t whose(Spot spot, std::int32_t floor) const {
        return taken_.at(note_of(spot, floor));
    }

    // Whether some floors of a column are free for an owner: each of them a
    // floor the lattice has, and nobody's or that owner's already.
    [[nodiscard]] bool free_for(Spot spot, Floors floors, std::size_t owner) const {
        if (!on_lattice(spot) || (floors >> static_cast<std::uint32_t>(lattice_.floors)) != 0) {
            return false;
        }
        for (std::int32_t floor = 0; floor < lattice_.floors; ++floor) {
            const std::size_t now = whose(spot, floor);
            if ((floors & (1U << static_cast<std::uint32_t>(floor))) != 0 && now != kNobody &&
                now != owner) {
                return false;
            }
        }
        return true;
    }

    void give(Spot spot, Floors floors, std::size_t owner) {
        for (std::int32_t floor = 0; floor < lattice_.floors; ++floor) {
            if ((floors & (1U << static_cast<std::uint32_t>(floor))) != 0) {
                whose(spot, floor) = owner;
            }
        }
    }

    // Takes back everything an owner was given.
    void forget(std::size_t owner) {
        std::ranges::replace(taken_, owner, kNobody);
    }

    // Whether a piece's block is on the lattice with all of it free, at a
    // spot. If so, gives it to an owner.
    bool take_block(const RoomPiece& piece, Spot at, std::size_t owner) {
        if (at.storey < 0 || at.storey + piece.size.y > lattice_.floors) {
            return false;
        }
        const Floors floors = floors_from(at.storey, piece.size.y);
        const auto each_column = [&](const auto& does) {
            for (std::int32_t x = 0; x < piece.size.x; ++x) {
                for (std::int32_t z = 0; z < piece.size.z; ++z) {
                    if (!does(Spot{.x = at.x + x, .z = at.z + z, .storey = at.storey})) {
                        return false;
                    }
                }
            }
            return true;
        };
        if (!each_column([&](Spot spot) { return free_for(spot, floors, kNobody); })) {
            return false;
        }
        return each_column([&](Spot spot) {
            give(spot, floors, owner);
            return true;
        });
    }

    // Whether a piece will do for a room of the plan: it has a doorway for
    // each of the room's ways, and one for the way in if the room is the
    // start; it takes as many drops as come to the room; it has somewhere
    // for each key that lies there; it has gold if the room is the goal and
    // not otherwise; and a dungeon can start in it if this one does.
    [[nodiscard]] bool suits(const RoomPiece& piece, std::size_t room) const {
        std::size_t doors = room == kPlanStart ? 1 : 0;
        std::size_t drops = 0;
        for (const PlanWay& way : plan_.ways) {
            doors += way.from == room || way.to == room ? 1 : 0;
            drops += way.kind == WayKind::Drop && way.to == room ? 1 : 0;
        }
        const auto keys = static_cast<std::size_t>(std::ranges::count(plan_.keys, room));
        const auto takes = static_cast<std::size_t>(std::ranges::count_if(
            piece.doorways, [](const Doorway& doorway) { return doorway.takes_drop; }));
        return piece.doorways.size() >= doors && takes >= drops && piece.keys.size() >= keys &&
               piece.gold.empty() == (room != kPlanGoal) && (room != kPlanStart || piece.start);
    }

    // The pieces that will do for a room, each turned every way, in an
    // order chosen by chance.
    std::vector<const RoomPiece*> pieces_for(std::size_t room) {
        std::vector<const RoomPiece*> pieces;
        const std::vector<std::array<RoomPiece, 4>>& all = turned_pieces();
        for (const std::size_t index : any_order(all.size())) {
            if (!suits(all.at(index).front(), room)) {
                continue;
            }
            for (const std::size_t quarters : any_order(4)) {
                pieces.push_back(&all.at(index).at(quarters));
            }
        }
        return pieces;
    }

    // The start: a piece with a doorway that leads west out of its west
    // column, put so that that doorway is where the way in comes through
    // the west face.
    bool place_start() {
        const Spot mouth = {
            .x = 0,
            .z = lattice_.south / 2,
            .storey = lattice_.floors - kMouthBelowTop,
        };
        for (const RoomPiece* piece : pieces_for(kPlanStart)) {
            for (std::size_t door = 0; door < piece->doorways.size(); ++door) {
                const Doorway& doorway = piece->doorways.at(door);
                if (doorway.out != world::Side::West || doorway.sill.x >= kPitch) {
                    continue;
                }
                Room room = {.turned = piece, .at = {}, .used = {}, .mouth = door};
                room.at = {
                    .x = 0,
                    .z = mouth.z - (doorway.sill.z / kPitch),
                    .storey = mouth.storey - (doorway.sill.y / kStorey),
                };
                if (take_block(*piece, room.at, kPlanStart)) {
                    room.used.assign(piece->doorways.size(), false);
                    room.used.at(door) = true;
                    layout_.rooms.at(kPlanStart) = std::move(room);
                    return true;
                }
            }
        }
        return false;
    }

    // Rooms one after another, outwards from the start, each beside the
    // room it was reached from. `joined` is told which ways that settles.
    bool place_rooms(std::vector<bool>& joined) {
        std::vector<bool> placed(plan_.rooms.size(), false);
        placed.at(kPlanStart) = true;
        std::vector<std::size_t> queue = {kPlanStart};
        for (std::size_t head = 0; head < queue.size(); ++head) {
            const std::size_t placed_one = queue.at(head);
            for (std::size_t index = 0; index < plan_.ways.size(); ++index) {
                const PlanWay& way = plan_.ways.at(index);
                if (way.from != placed_one && way.to != placed_one) {
                    continue;
                }
                const std::size_t next = way.from == placed_one ? way.to : way.from;
                if (placed.at(next)) {
                    continue;
                }
                if (!place_beside(next, placed_one, index)) {
                    return false;
                }
                placed.at(next) = true;
                joined.at(index) = true;
                queue.push_back(next);
            }
        }
        return true;
    }

    // The floors a doorway may be on, facing a doorway on `floor` that it
    // is joined to by `way`, most wanted first. A drop decides it. An open
    // way is level or goes down as often as each other, and up half as
    // often: a dungeon goes down more than it comes up.
    std::array<std::int32_t, 3> storeys_facing(std::int32_t floor, const PlanWay& way,
                                               bool from_placed) {
        if (way.kind == WayKind::Drop) {
            const std::int32_t storey = from_placed ? floor - 1 : floor + 1;
            return {storey, storey, storey};
        }
        const std::uint32_t which = chance_.below(5);
        if (which < 2) {
            return {floor, floor - 1, floor + 1};
        }
        if (which < 4) {
            return {floor - 1, floor, floor + 1};
        }
        return {floor + 1, floor, floor - 1};
    }

    // Puts a room beside one that is placed, joined by a way: every piece
    // that suits it, every way round, until one goes.
    bool place_beside(std::size_t room, std::size_t placed, std::size_t index) {
        for (const RoomPiece* piece : pieces_for(room)) {
            Room fresh = {.turned = piece, .at = {}, .used = {}, .mouth = kNone};
            fresh.used.assign(piece->doorways.size(), false);
            if (face(fresh, room, placed, index)) {
                layout_.rooms.at(room) = std::move(fresh);
                return true;
            }
        }
        return false;
    }

    // Finds a doorway of a fresh room and a free doorway of a placed one
    // that can face each other across the gap between two columns, with the
    // way between them, and puts the fresh room there.
    bool face(Room& fresh, std::size_t room, std::size_t placed, std::size_t index) {
        const PlanWay& way = plan_.ways.at(index);
        Room& old = layout_.rooms.at(placed);
        const bool drop = way.kind == WayKind::Drop;
        for (const std::size_t theirs : any_order(old.piece().doorways.size())) {
            const Doorway& there = old.piece().doorways.at(theirs);
            if (old.used.at(theirs) || (drop && way.to == placed && !there.takes_drop)) {
                continue;
            }
            for (const std::size_t mine : any_order(fresh.piece().doorways.size())) {
                const Doorway& here = fresh.piece().doorways.at(mine);
                if (here.out != opposite(there.out) ||
                    (drop && way.to == room && !here.takes_drop)) {
                    continue;
                }
                if (put_facing(fresh, room, here, spot_of(old, there), there.out, placed, way)) {
                    old.used.at(theirs) = true;
                    fresh.used.at(mine) = true;
                    layout_.ways.at(index).from_door = way.from == room ? mine : theirs;
                    layout_.ways.at(index).to_door = way.from == room ? theirs : mine;
                    return true;
                }
            }
        }
        return false;
    }

    // Puts a fresh room so that one of its doorways is in the column beyond
    // a doorway of a placed room, on a floor the way between them allows,
    // if the room's block and the ramp between, if there is one, have the
    // floors they need.
    bool put_facing(Room& fresh, std::size_t room, const Doorway& here, Spot there, world::Side out,
                    std::size_t placed, const PlanWay& way) {
        const Spot facing = beside(there, out);
        for (const std::int32_t storey : storeys_facing(there.storey, way, way.from == placed)) {
            fresh.at = {
                .x = facing.x - (here.sill.x / kPitch),
                .z = facing.z - (here.sill.z / kPitch),
                .storey = storey - (here.sill.y / kStorey),
            };
            if (!take_block(fresh.piece(), fresh.at, room)) {
                continue;
            }
            const Spot mine = {.x = facing.x, .z = facing.z, .storey = storey};
            const Floors ramp =
                way.kind == WayKind::Drop ? 0U : floors_of_ramp(there.storey, storey);
            if (free_for(mine, ramp, room) && free_for(there, ramp, placed)) {
                give(mine, ramp, room);
                give(there, ramp, placed);
                return true;
            }
            forget(room);
        }
        return false;
    }

    // What a passage is being led between, and how.
    struct Lead {
        std::size_t from = 0; // the room it leaves
        std::size_t to = 0;   // the room it comes to
        Spot start;           // the doorway it leaves by
        world::Side out = world::Side::East;
        Spot end; // the doorway it comes to
        world::Side in = world::Side::East;
        bool drop = false; // whether its last step is a drop into the room
    };

    // Whether the last step of a passage can be from `here`, which `owner`
    // owns, to the doorway it is led to: from the column that doorway leads
    // out to, on the floor a drop needs or within a floor of the doorway's,
    // with the floors of the ramp between free at both ends.
    [[nodiscard]] bool arrives(const Lead& lead, Spot here, std::size_t owner) const {
        if (!same_column(here, beside(lead.end, lead.in))) {
            return false;
        }
        if (lead.drop) {
            return here.storey == lead.end.storey + 1;
        }
        const Floors ramp = floors_of_ramp(here.storey, lead.end.storey);
        return std::abs(here.storey - lead.end.storey) <= 1 && free_for(here, ramp, owner) &&
               free_for(lead.end, ramp, lead.to);
    }

    // Whether a passage that has so many bends still to make may make the
    // next of them at `next`, from `here`, which `owner` owns: in a column
    // it has not been in and does not end in, near enough to the column its
    // last bend has to be in
    // that the rest can make up the difference, both across and in floors,
    // and with its floors and those of the ramp to it free.
    [[nodiscard]] bool may_bend(const Lead& lead, const std::vector<Spot>& path, Spot next,
                                std::size_t owner, std::int32_t left) const {
        const Spot last = beside(lead.end, lead.in);
        if (!on_lattice(next) || next.storey < 0 || next.storey + 2 > lattice_.floors ||
            columns_between(next, last) > left - 1) {
            return false;
        }
        // A drop is a step that makes up nothing, and comes from a floor up.
        const std::int32_t arrive = lead.drop ? lead.end.storey + 1 : lead.end.storey;
        if (std::abs(arrive - next.storey) > left - (lead.drop ? 1 : 0)) {
            return false;
        }
        // Nor in the column of either doorway: the ramps at the ends of the
        // passage take floors there that are not kept until it all is.
        const bool been =
            same_column(next, lead.end) ||
            std::ranges::any_of(path, [next](Spot spot) { return same_column(spot, next); });
        const Spot here = path.back();
        const Floors ramp = floors_of_ramp(here.storey, next.storey);
        return !been && free_for(next, floors_of_bend(next.storey) | ramp, kNobody) &&
               free_for(here, ramp, owner);
    }

    // Leads a way between two rooms that are already placed: from a free
    // doorway of the first to a free doorway of the second, whichever pair
    // a passage can be found for first.
    bool lead(std::size_t index) {
        const PlanWay& way = plan_.ways.at(index);
        Room& from = layout_.rooms.at(way.from);
        Room& to = layout_.rooms.at(way.to);
        const bool drop = way.kind == WayKind::Drop;
        std::uint32_t looks = 0;
        for (const std::size_t leave : any_order(from.piece().doorways.size())) {
            for (const std::size_t come : any_order(to.piece().doorways.size())) {
                const Doorway& out = from.piece().doorways.at(leave);
                const Doorway& in = to.piece().doorways.at(come);
                if (from.used.at(leave) || to.used.at(come) || (drop && !in.takes_drop)) {
                    continue;
                }
                const Lead lead = {
                    .from = way.from,
                    .to = way.to,
                    .start = spot_of(from, out),
                    .out = out.out,
                    .end = spot_of(to, in),
                    .in = in.out,
                    .drop = drop,
                };
                if (lead_between(index, lead, looks)) {
                    from.used.at(leave) = true;
                    to.used.at(come) = true;
                    layout_.ways.at(index).from_door = leave;
                    layout_.ways.at(index).to_door = come;
                    return true;
                }
            }
        }
        return false;
    }

    // Leads a passage between two doorways: straight across, if they face
    // each other across one gap, and otherwise with the fewest bends that
    // there is room for.
    bool lead_between(std::size_t index, const Lead& lead, std::uint32_t& looks) {
        const Spot first = beside(lead.start, lead.out);
        const Spot last = beside(lead.end, lead.in);
        if (same_column(first, lead.end)) {
            if (lead.in != opposite(lead.out) || !arrives(lead, lead.start, lead.from)) {
                return false;
            }
            keep(index, lead, {lead.start});
            return true;
        }
        const std::int32_t least = columns_between(first, last) + 1;
        for (std::int32_t bends = least; bends <= least + 6; bends += 2) {
            std::vector<Spot> path = {lead.start};
            if (walk(lead, path, bends, looks)) {
                keep(index, lead, path);
                return true;
            }
        }
        return false;
    }

    // Goes on from a doorway, by exactly so many bends, to where the
    // passage can come to the doorway it is led to: every way on from each
    // bend in turn, to each side and up, down or level, in an order chosen
    // by chance, going back when none leads anywhere. The first bend is
    // straight out of the doorway. False if there is no such path, or if
    // looking for one has gone on too long.
    bool walk(const Lead& lead, std::vector<Spot>& path, std::int32_t bends, std::uint32_t& looks) {
        // For each spot of the path, the ways on from it and how many of
        // them have been tried: three floors for each of four sides.
        struct Choice {
            Sides order{};
            std::uint32_t first_rise = 0;
            std::size_t tried = 0;
        };
        const auto choice = [this] {
            return Choice{.order = sides(), .first_rise = chance_.below(3), .tried = 0};
        };
        std::vector<Choice> choices = {choice()};
        while (!choices.empty() && looks < kMostLooks) {
            looks += 1;
            const Spot here = path.back();
            const bool at_door = path.size() == 1;
            const std::size_t owner = at_door ? lead.from : kNobody;
            const std::int32_t left = bends - (static_cast<std::int32_t>(path.size()) - 1);
            if (left == 0 && arrives(lead, here, owner)) {
                return true;
            }
            Choice& now = choices.back();
            if (left == 0 || now.tried == 12) {
                choices.pop_back();
                path.pop_back();
                continue;
            }
            const world::Side side = now.order.at(now.tried / 3);
            const std::int32_t rise =
                static_cast<std::int32_t>((now.first_rise + now.tried) % 3U) - 1;
            now.tried += 1;
            Spot next = beside(here, side);
            next.storey += rise;
            if ((!at_door || side == lead.out) && may_bend(lead, path, next, owner, left)) {
                path.push_back(next);
                choices.push_back(choice());
            }
        }
        return false;
    }

    // Keeps a path as a way's passage: its bends, and the floors that they
    // and its ramps take.
    void keep(std::size_t index, const Lead& lead, const std::vector<Spot>& path) {
        // Who owns each spot of the path: the first room, then a new owner
        // for each bend, and last the room it is led to.
        std::vector<std::size_t> owners = {lead.from};
        for (std::size_t at = 1; at < path.size(); ++at) {
            owners.push_back(plan_.rooms.size() + bends_);
            bends_ += 1;
            give(path.at(at), floors_of_bend(path.at(at).storey), owners.back());
            layout_.ways.at(index).bends.push_back(path.at(at));
        }
        std::vector<Spot> all = path;
        all.push_back(lead.end);
        owners.push_back(lead.to);
        for (std::size_t at = 1; at < all.size(); ++at) {
            const bool drops = lead.drop && at + 1 == all.size();
            const Floors ramp =
                drops ? 0U : floors_of_ramp(all.at(at - 1).storey, all.at(at).storey);
            give(all.at(at - 1), ramp, owners.at(at - 1));
            give(all.at(at), ramp, owners.at(at));
        }
    }

    const Plan& plan_;
    Lattice lattice_;
    chance::Stream& chance_;
    Layout layout_;
    // For each column, whose each of its floors is.
    std::vector<std::size_t> taken_;
    // How many bends have been kept.
    std::size_t bends_ = 0;
};

// Carves hollows out of a block of rock and puts things in them: what a
// dungeon is made with. Everything is measured in cells from a base.
class Carver {
public:
    explicit Carver(world::Cell base) : base_(base) {}

    [[nodiscard]] world::Box placed(const world::Box& box) const {
        return {.low = base_ + box.low, .size = box.size};
    }

    [[nodiscard]] world::Position position(world::Cell cell) const {
        return position_of(base_ + cell);
    }

    // A roofed space made of these boxes of air.
    void roofed(const std::vector<world::Box>& air) {
        world::Space space;
        for (const world::Box& box : air) {
            space.boxes.push_back(placed(box));
            roofed_.push_back(box);
        }
        dungeon_.spaces.push_back(std::move(space));
    }

    // A hollow that is open to the sky: a place of its own, and part of the
    // open air.
    void open(const world::Box& hollow) {
        open_.push_back(hollow);
    }

    // Something standing in a hollow.
    void thing(const RoomThing& thing) {
        things_.push_back(on_grid(thing.shape, placed(thing.box), thing.surface, thing.high));
    }

    // Fills a block with rock wherever no hollow is, with the field on top
    // of it and the open air over that, and puts in what stands in the
    // hollows. With `within`, the rock is in two parts: a shell that is the
    // block outside that box, which only the hollows that are open to the
    // sky are cut out of, so that its pieces do not depend on what is
    // inside; and the box itself, which the roofed hollows are cut out of.
    // Every roofed hollow has to be inside it and every open one outside.
    // Without `field`, the top of the block is stone like the rest.
    void rock(const world::Box& block, const std::optional<world::Box>& within = std::nullopt,
              bool field = true) {
        open_places();
        dungeon_.sky.boxes.push_back(air_above(placed(block)));
        std::vector<world::Box> solid;
        if (within) {
            std::vector<world::Box> outside = {*within};
            outside.insert(outside.end(), open_.begin(), open_.end());
            solid = without({block}, outside);
            const std::vector<world::Box> inside = without({*within}, roofed_);
            solid.insert(solid.end(), inside.begin(), inside.end());
        } else {
            std::vector<world::Box> hollows = roofed_;
            hollows.insert(hollows.end(), open_.begin(), open_.end());
            solid = without({block}, hollows);
        }
        const std::int32_t top = block.low.y + block.size.y;
        for (const world::Box& part : solid) {
            const bool grass = field && part.low.y + part.size.y == top;
            dungeon_.pieces.push_back(
                on_grid(world::Shape::Box, placed(part),
                        grass ? world::Surface::Grass : world::Surface::Stone));
        }
        dungeon_.pieces.insert(dungeon_.pieces.end(), things_.begin(), things_.end());
    }

    // No rock at all: only the hollows that are open to the sky, as places,
    // and what stands in them.
    void bare() {
        open_places();
        dungeon_.pieces.insert(dungeon_.pieces.end(), things_.begin(), things_.end());
    }

    void visit(world::Cell feet) {
        dungeon_.circuit.push_back(position(feet));
    }

    world::Level& dungeon() {
        return dungeon_;
    }

private:
    // Each hollow that is open to the sky is a place, and part of the open
    // air.
    void open_places() {
        for (const world::Box& hollow : open_) {
            dungeon_.spaces.push_back({.boxes = {placed(hollow)}});
            dungeon_.sky.boxes.push_back(placed(hollow));
        }
        dungeon_.open_spaces = open_.size();
    }

    // What is left of some boxes of rock when some hollows are cut out of
    // them, as boxes.
    [[nodiscard]] static std::vector<world::Box> without(std::vector<world::Box> solid,
                                                         const std::vector<world::Box>& hollows) {
        for (const world::Box& hollow : hollows) {
            std::vector<world::Box> left;
            for (const world::Box& part : solid) {
                add_without(left, part, hollow);
            }
            solid = std::move(left);
        }
        return solid;
    }

    world::Cell base_;
    world::Level dungeon_;
    // The hollows that are roofed, and those that are open to the sky.
    std::vector<world::Box> roofed_;
    std::vector<world::Box> open_;
    // What stands in the hollows.
    std::vector<world::Piece> things_;
};

// The slab where the gold was, with its middle at a place, at its foot.
constexpr world::Box slab_at(world::Cell middle) {
    return {
        .low = {middle.x - kGoldReach, middle.y, middle.z - kGoldReach},
        .size = {2 * kGoldReach, kGoldHigh, 2 * kGoldReach},
    };
}

// The air of a room piece and what stands in it, with the piece's block at
// `origin`.
void carve_piece(Carver& carver, const RoomPiece& piece, world::Cell origin) {
    std::vector<world::Box> air;
    air.reserve(piece.air.size());
    for (const world::Box& box : piece.air) {
        air.push_back({.low = origin + box.low, .size = box.size});
    }
    carver.roofed(air);
    for (RoomThing thing : piece.things) {
        thing.box.low = origin + thing.box.low;
        carver.thing(thing);
    }
    if (!piece.gold.empty()) {
        carver.thing({
            .shape = world::Shape::Box,
            .box = slab_at(origin + piece.gold.back()),
            .high = world::Side::East,
            .surface = world::Surface::Stone,
        });
    }
}

// Where the middle of a bend is: of its floor.
constexpr world::Cell middle_of(Spot spot) {
    return {(spot.x * kPitch) + (kPitch / 2), spot.storey * kStorey,
            (spot.z * kPitch) + (kPitch / 2)};
}

constexpr world::Box bend_box(Spot spot) {
    const world::Cell middle = middle_of(spot);
    return {
        .low = {middle.x - kWayReach, middle.y, middle.z - kWayReach},
        .size = {2 * kWayReach, kWayHigh, 2 * kWayReach},
    };
}

// What of a dungeon under the land is outside its envelope: its cutting,
// open to the sky, with the ramp, the stone under that and the walls, and
// the block of stone that the way out leads to. See Cutting. The seed has
// no say in any of it.
void cut(Carver& carver, const world::Box& envelope, const Cutting& cutting) {
    const world::Cell mouth = mouth_of(lattice_of(envelope));
    const world::Cell base = envelope.low;
    const std::int32_t top = cutting.top - base.y;
    const std::int32_t rim = *std::ranges::max_element(cutting.rims) - base.y;
    const std::int32_t west = -cutting.length;
    const std::int32_t bottom = mouth.y - kFooting;
    const std::int32_t roof = lattice_of(envelope).floors * kStorey;
    const auto stone = [&carver](world::Cell low, world::Cell high,
                                 world::Shape shape = world::Shape::Box) {
        carver.thing({
            .shape = shape,
            .box = {.low = low, .size = high - low},
            .high = world::Side::West,
            .surface = world::Surface::Stone,
        });
    };
    carver.open({
        .low = {west, mouth.y, mouth.z - kTrenchReach},
        .size = {cutting.length, rim - mouth.y, 2 * kTrenchReach},
    });
    stone({west, mouth.y, mouth.z - kTrenchReach}, {0, top, mouth.z + kTrenchReach},
          world::Shape::Ramp);
    stone({west, bottom, mouth.z - kTrenchReach}, {0, mouth.y, mouth.z + kTrenchReach});
    for (std::size_t length = 0; length < cutting.rims.size(); ++length) {
        const std::int32_t from = west + (static_cast<std::int32_t>(length) * kCuttingStep);
        const std::int32_t high = cutting.rims.at(length) - base.y;
        stone({from, bottom, mouth.z - kTrenchReach - kCuttingWall},
              {from + kCuttingStep, high, mouth.z - kTrenchReach});
        stone({from, bottom, mouth.z + kTrenchReach},
              {from + kCuttingStep, high, mouth.z + kTrenchReach + kCuttingWall});
    }
    if (cutting.back - base.y > roof) {
        stone({0, roof, mouth.z - kTrenchReach - kCuttingWall},
              {kCuttingWall, cutting.back - base.y, mouth.z + kTrenchReach + kCuttingWall});
    }
    const world::Cell out = cutting.out - base;
    carver.thing({
        .shape = world::Shape::Box,
        .box =
            {
                .low = {out.x - kGoldReach, cutting.plinth_bottom - base.y, out.z - kGoldReach},
                .size = {2 * kGoldReach, cutting.out.y - cutting.plinth_bottom, 2 * kGoldReach},
            },
        .high = world::Side::East,
        .surface = world::Surface::Stone,
    });
}

// Refuses a cutting that a dungeon in an envelope cannot be come into by.
void check_cutting(const world::Box& envelope, const Cutting& cutting) {
    const world::Cell mouth = envelope.low + mouth_of(lattice_of(envelope));
    const std::int32_t fall = cutting.top - mouth.y;
    const bool walled =
        !cutting.rims.empty() &&
        static_cast<std::int32_t>(cutting.rims.size()) * kCuttingStep == cutting.length &&
        std::ranges::all_of(cutting.rims, [&mouth](std::int32_t rim) { return rim > mouth.y; });
    if (fall <= 0 || cutting.length < 2 * fall || !walled) {
        throw std::invalid_argument("a dungeon's cutting is too short or too steep, or unwalled");
    }
}

class Maker {
public:
    Maker(const Plan& plan, const Layout& layout, const world::Box& envelope,
          const std::optional<Cutting>& cutting)
        : plan_(plan), layout_(layout), envelope_(envelope), lattice_(lattice_of(envelope)),
          cutting_(cutting), carver_(envelope.low) {}

    world::Level make() {
        for (const Room& room : layout_.rooms) {
            carve_piece(carver_, room.piece(), origin(room));
        }
        for (std::size_t way = 0; way < plan_.ways.size(); ++way) {
            add_way(way);
        }
        add_locks();
        // From the west face in to the start's doorway, level.
        const Room& start = layout_.rooms.at(kPlanStart);
        std::vector<world::Box> porch;
        join(mouth_of(lattice_), in_room(start, start.piece().doorways.at(start.mouth).sill), false,
             porch);
        carver_.roofed(porch);
        // What is outside the envelope, which the seed has no say in.
        if (cutting_) {
            in_cutting(*cutting_);
        } else {
            in_field();
        }
        return std::move(carver_.dungeon());
    }

    // A field of its own: the field is over the top of the envelope, and
    // the way in comes down from it in a trench to the middle of the
    // envelope's west face. Rock goes all round.
    void in_field() {
        const world::Cell mouth = mouth_of(lattice_);
        const std::int32_t field = (lattice_.floors * kStorey) + kRoof;
        const std::int32_t rise = field - mouth.y;
        const world::Box trench = {
            .low = {-2 * rise, mouth.y, mouth.z - kTrenchReach},
            .size = {2 * rise, rise, 2 * kTrenchReach},
        };
        carver_.open(trench);
        carver_.thing({
            .shape = world::Shape::Ramp,
            .box = trench,
            .high = world::Side::West,
            .surface = world::Surface::Stone,
        });

        // Out on the field: where the trench begins, where a player starts,
        // a little further off, and beside that where the way out leads.
        const world::Cell outside = {trench.low.x - 3, field, mouth.z};
        const world::Cell begin = outside + world::Cell(-9, 0, 0);
        const world::Cell out = begin + world::Cell(0, 0, -kOutAside);
        add_way_out(out + world::Cell(0, kGoldHigh, 0), slab_at(out));

        const world::Cell low = {trench.low.x - kMargin, -kFooting, -kMargin};
        const world::Cell high = {envelope_.size.x + kMargin, field, envelope_.size.z + kMargin};
        carver_.rock({.low = low, .size = high - low},
                     world::Box{.low = {}, .size = envelope_.size});

        carver_.dungeon().start = carver_.position(begin);
        add_circuit({carver_.position(outside)}, carver_.position(begin));
    }

    // A cutting in the land: see Cutting. The rock is the envelope's and no
    // more, and what is outside it is the cutting and the block of stone
    // that the way out leads to.
    void in_cutting(const Cutting& cutting) {
        cut(carver_, envelope_, cutting);
        const world::Cell out = cutting.out - envelope_.low;
        add_portal_out(out);
        carver_.rock({.low = {}, .size = envelope_.size},
                     world::Box{.low = {}, .size = envelope_.size}, false);
        carver_.dungeon().start = cutting.approach;
        add_circuit({cutting.approach}, carver_.position(out));
    }

    // Where to stand on either side of each door: just inside the doorway
    // it is at, and at the first place beyond it.
    [[nodiscard]] std::vector<std::array<world::Position, 2>> doors() const {
        std::vector<std::array<world::Position, 2>> found(plan_.keys.size());
        for (std::size_t way = 0; way < plan_.ways.size(); ++way) {
            if (plan_.ways.at(way).lock != kNoLock) {
                const std::vector<world::Cell> along = places_along(way);
                found.at(plan_.ways.at(way).lock) = {
                    carver_.position(along.at(0)),
                    carver_.position(along.at(1)),
                };
            }
        }
        return found;
    }

    // Where each drop is: the last place before the room it comes into, and
    // just inside that room.
    [[nodiscard]] std::vector<std::array<world::Position, 2>> drops() const {
        std::vector<std::array<world::Position, 2>> found;
        for (std::size_t way = 0; way < plan_.ways.size(); ++way) {
            if (plan_.ways.at(way).kind == WayKind::Drop) {
                const std::vector<world::Cell> along = places_along(way);
                found.push_back({
                    carver_.position(along.at(along.size() - 2)),
                    carver_.position(along.back()),
                });
            }
        }
        return found;
    }

    [[nodiscard]] std::vector<std::string_view> pieces() const {
        std::vector<std::string_view> names;
        names.reserve(layout_.rooms.size());
        for (const Room& room : layout_.rooms) {
            names.push_back(room.piece().name);
        }
        return names;
    }

private:
    // Where the block of a room's piece is, and a place of the piece.
    [[nodiscard]] static world::Cell origin(const Room& room) {
        return {room.at.x * kPitch, room.at.storey * kStorey, room.at.z * kPitch};
    }

    [[nodiscard]] static world::Cell in_room(const Room& room, world::Cell place) {
        return origin(room) + place;
    }

    // The air of a passage from one sill to another, which are on the same
    // line through the middles of columns, and the ramp in it if their
    // floors differ. A drop keeps to the higher floor all the way.
    void join(world::Cell a, world::Cell b, bool drop, std::vector<world::Box>& air) {
        const bool east = a.z == b.z;
        const bool a_first = east ? a.x < b.x : a.z < b.z;
        const world::Cell near = a_first ? a : b;
        const world::Cell far = a_first ? b : a;
        const std::int32_t from = east ? near.x : near.z;
        const std::int32_t to = east ? far.x : far.z;
        const auto box = [&](std::int32_t begin, std::int32_t end, std::int32_t low,
                             std::int32_t high) {
            const world::Cell from_low = east ? world::Cell(begin, low, near.z - kWayReach)
                                              : world::Cell(near.x - kWayReach, low, begin);
            const world::Cell size = east ? world::Cell(end - begin, high - low, 2 * kWayReach)
                                          : world::Cell(2 * kWayReach, high - low, end - begin);
            return world::Box{.low = from_low, .size = size};
        };
        if (drop || near.y == far.y) {
            const std::int32_t floor = std::max(near.y, far.y);
            air.push_back(box(from, to, floor, floor + kWayHigh));
            return;
        }
        const std::int32_t ramp = from + ((to - from - kRampRun) / 2);
        const std::int32_t low = std::min(near.y, far.y);
        const std::int32_t high = std::max(near.y, far.y);
        if (ramp > from) {
            air.push_back(box(from, ramp, near.y, near.y + kWayHigh));
        }
        air.push_back(box(ramp, ramp + kRampRun, low, high + kWayHigh));
        if (to > ramp + kRampRun) {
            air.push_back(box(ramp + kRampRun, to, far.y, far.y + kWayHigh));
        }
        const bool rises = far.y > near.y;
        const world::Side south_or_east = east ? world::Side::East : world::Side::South;
        const world::Side north_or_west = east ? world::Side::West : world::Side::North;
        carver_.thing({
            .shape = world::Shape::Ramp,
            .box = box(ramp, ramp + kRampRun, low, high),
            .high = rises ? south_or_east : north_or_west,
            .surface = world::Surface::Stone,
        });
    }

    // The sill of a way's doorway in its first room, and in its second.
    [[nodiscard]] world::Cell sill_out(std::size_t way) const {
        const Room& room = layout_.rooms.at(plan_.ways.at(way).from);
        return in_room(room, room.piece().doorways.at(layout_.ways.at(way).from_door).sill);
    }

    [[nodiscard]] world::Cell sill_in(std::size_t way) const {
        const Room& room = layout_.rooms.at(plan_.ways.at(way).to);
        return in_room(room, room.piece().doorways.at(layout_.ways.at(way).to_door).sill);
    }

    // The air of a way, as one place to be in; or, if its passage is so long
    // that it would be more boxes than a place may have, as two or more,
    // each beginning at a bend and much the same size.
    void add_way(std::size_t way) {
        const std::vector<Spot>& bends = layout_.ways.at(way).bends;
        const bool drop = plan_.ways.at(way).kind == WayKind::Drop;
        // From each sill to the next, and the bend that comes to. A bend's
        // sills are where its square meets the passages to either side.
        std::vector<std::vector<world::Box>> stretches;
        std::size_t boxes = 0;
        world::Cell from = sill_out(way);
        for (std::size_t at = 0; at <= bends.size(); ++at) {
            stretches.emplace_back();
            if (at == bends.size()) {
                join(from, sill_in(way), drop, stretches.back());
            } else {
                const world::Cell middle = middle_of(bends.at(at));
                const world::Cell next =
                    at + 1 < bends.size() ? middle_of(bends.at(at + 1)) : sill_in(way);
                join(from, towards(middle, from), false, stretches.back());
                stretches.back().push_back(bend_box(bends.at(at)));
                from = towards(middle, next);
            }
            boxes += stretches.back().size();
        }
        const std::size_t places =
            std::max<std::size_t>((boxes + world::kMostSpaceBoxes - 1) / world::kMostSpaceBoxes, 1);
        const std::size_t each = (boxes + places - 1) / places;
        std::vector<world::Box> air;
        for (const std::vector<world::Box>& stretch : stretches) {
            if (!air.empty() && air.size() + stretch.size() > each) {
                carver_.roofed(air);
                air.clear();
            }
            air.insert(air.end(), stretch.begin(), stretch.end());
        }
        carver_.roofed(air);
    }

    // The point of a bend's square that is nearest another point on one of
    // the lines through its middle, at the bend's own height: the middle of
    // the side that a passage to there leaves by.
    [[nodiscard]] static world::Cell towards(world::Cell middle, world::Cell other) {
        const auto step = [](std::int32_t from, std::int32_t to) {
            if (to == from) {
                return 0;
            }
            return to > from ? kWayReach : -kWayReach;
        };
        return middle + world::Cell(step(middle.x, other.x), 0, step(middle.z, other.z));
    }

    // The places a bot goes by along a way, from just inside the doorway of
    // its first room to just inside the doorway of its second.
    [[nodiscard]] std::vector<world::Cell> places_along(std::size_t way) const {
        const PlanWay& plan = plan_.ways.at(way);
        const Route& route = layout_.ways.at(way);
        const Room& from = layout_.rooms.at(plan.from);
        const Room& to = layout_.rooms.at(plan.to);
        std::vector<world::Cell> places = {
            in_room(from, from.piece().paths.at(route.from_door).front()),
        };
        for (const Spot bend : route.bends) {
            places.push_back(middle_of(bend));
        }
        places.push_back(in_room(to, to.piece().paths.at(route.to_door).front()));
        return places;
    }

    // Where a key lies, in cells: at the next of the places its room's
    // piece has for keys that no key before it has.
    [[nodiscard]] world::Cell key_at(std::size_t key) const {
        const std::size_t room = plan_.keys.at(key);
        const auto before = std::count(plan_.keys.begin(),
                                       plan_.keys.begin() + static_cast<std::ptrdiff_t>(key), room);
        return in_room(layout_.rooms.at(room),
                       layout_.rooms.at(room).piece().keys.at(static_cast<std::size_t>(before)));
    }

    // The doors and keys. A door fills its passage from side to side and
    // floor to roof, just outside the doorway of the way's first room,
    // where the passage is always level.
    void add_locks() {
        std::vector<world::Lock>& locks = carver_.dungeon().locks;
        locks.resize(plan_.keys.size());
        for (std::size_t way = 0; way < plan_.ways.size(); ++way) {
            const std::size_t lock = plan_.ways.at(way).lock;
            if (lock == kNoLock) {
                continue;
            }
            const Room& room = layout_.rooms.at(plan_.ways.at(way).from);
            const world::Side out = room.piece().doorways.at(layout_.ways.at(way).from_door).out;
            const world::Cell sill = sill_out(way);
            const world::Cell to = toward(out);
            // A box from the sill a door's thickness outwards, and the
            // passage's width across.
            const world::Cell near = sill + world::Cell(to.z * kWayReach, 0, to.x * kWayReach);
            const world::Cell far =
                sill + world::Cell((to.x * kDoorThick) - (to.z * kWayReach), kWayHigh,
                                   (to.z * kDoorThick) - (to.x * kWayReach));
            const world::Cell low = {std::min(near.x, far.x), sill.y, std::min(near.z, far.z)};
            const world::Cell high = {std::max(near.x, far.x), far.y, std::max(near.z, far.z)};
            locks.at(lock) = {
                .door = carver_.placed({.low = low, .size = high - low}),
                .key = carver_.position(key_at(lock)),
                .id = lock,
            };
        }
    }

    // The last way to where the gold was, in the goal: from the place
    // before it, which is the hub if the gold is all in one place, to the
    // top of the slab there. Along whichever of east and south it goes most.
    [[nodiscard]] std::array<world::Cell, 2> to_gold() const {
        const Room& goal = layout_.rooms.at(kPlanGoal);
        const std::vector<world::Cell>& gold = goal.piece().gold;
        const world::Cell last = in_room(goal, gold.back()) + world::Cell(0, kGoldHigh, 0);
        const world::Cell before =
            in_room(goal, gold.size() > 1 ? gold.at(gold.size() - 2) : goal.piece().hub);
        return {before, last};
    }

    // The way out: a doorway standing across the slab where the gold was, in
    // the goal, facing the way it is come up to, and a block of stone
    // outside, which going through it leads to the top of, at `to`.
    void add_way_out(world::Cell to, const world::Box& stone) {
        carver_.thing({
            .shape = world::Shape::Box,
            .box = stone,
            .high = world::Side::East,
            .surface = world::Surface::Stone,
        });
        add_portal_out(to);
    }

    // The doorway of the way out alone, which leads to `to`.
    void add_portal_out(world::Cell to) {
        const auto [before, last] = to_gold();
        const world::Cell along = last - before;
        carver_.dungeon().portals.push_back({
            .at = carver_.position(last),
            .facing = std::abs(along.x) >= std::abs(along.z) ? std::uint8_t{0} : std::uint8_t{1},
            .to = carver_.position(to),
            .turn = 0,
        });
    }

    // Goes from a room's hub out to one of its doorways, or from the
    // doorway in to the hub: the places of the doorway's path, but for the
    // hub when going out, since that is where it is already.
    void walk_room(const Room& room, std::size_t door, bool inwards) {
        const std::vector<world::Cell>& path = room.piece().paths.at(door);
        if (inwards) {
            for (const world::Cell place : path) {
                carver_.visit(in_room(room, place));
            }
            return;
        }
        for (std::size_t at = path.size() - 1; at > 0; --at) {
            carver_.visit(in_room(room, path.at(at - 1)));
        }
    }

    // The way a test walks: from the places `before`, outside, in along
    // every way of the plan, onto the gold last, which puts it outside
    // again, and to `after`.
    void add_circuit(const std::vector<world::Position>& before, const world::Position& after) {
        // The keys of a room are gone to as soon as it is come to, each one
        // once, and then its hub again.
        std::vector<bool> taken(plan_.keys.size(), false);
        const auto take_keys = [&](std::size_t room) {
            for (std::size_t key = 0; key < plan_.keys.size(); ++key) {
                if (plan_.keys.at(key) == room && !taken.at(key)) {
                    taken.at(key) = true;
                    carver_.visit(key_at(key));
                    carver_.visit(
                        in_room(layout_.rooms.at(room), layout_.rooms.at(room).piece().hub));
                }
            }
        };
        const Room& start = layout_.rooms.at(kPlanStart);
        for (const world::Position& place : before) {
            carver_.dungeon().circuit.push_back(place);
        }
        walk_room(start, start.mouth, true);
        take_keys(kPlanStart);
        for (const PlanStep step : tour(plan_)) {
            const Route& route = layout_.ways.at(step.way);
            const std::size_t leaves = left_by(plan_, step);
            const std::size_t comes = come_to(plan_, step);
            walk_room(layout_.rooms.at(leaves), step.forwards ? route.from_door : route.to_door,
                      false);
            std::vector<Spot> bends = route.bends;
            if (!step.forwards) {
                std::ranges::reverse(bends);
            }
            for (const Spot bend : bends) {
                carver_.visit(middle_of(bend));
            }
            walk_room(layout_.rooms.at(comes), step.forwards ? route.to_door : route.from_door,
                      true);
            take_keys(comes);
        }
        // Up to where the gold was, onto the slab there, and on through the
        // doorway across it, a metre beyond its middle.
        const Room& goal = layout_.rooms.at(kPlanGoal);
        for (std::size_t at = 0; at < goal.piece().gold.size(); ++at) {
            const bool last = at + 1 == goal.piece().gold.size();
            carver_.visit(in_room(goal, goal.piece().gold.at(at)) +
                          world::Cell(0, last ? kGoldHigh : 0, 0));
        }
        const auto [up_from, onto] = to_gold();
        const world::Cell along = onto - up_from;
        const world::Cell beyond = std::abs(along.x) >= std::abs(along.z)
                                       ? world::Cell(along.x < 0 ? -kGoldReach : kGoldReach, 0, 0)
                                       : world::Cell(0, 0, along.z < 0 ? -kGoldReach : kGoldReach);
        carver_.visit(onto + beyond);
        carver_.dungeon().places_to_gold = carver_.dungeon().circuit.size();
        carver_.dungeon().circuit.push_back(after);
    }

    const Plan& plan_;
    const Layout& layout_;
    world::Box envelope_;
    Lattice lattice_;
    std::optional<Cutting> cutting_;
    Carver carver_;
};

// The dungeon of a seed in an envelope, in a field of its own or under the
// land, come into by a cutting.
MadeDungeon made_in(std::uint64_t seed, const world::Box& envelope,
                    const std::optional<Cutting>& cutting);

// A seed of its own for each thing that is tried.
constexpr std::uint64_t seed_for(std::uint64_t seed, std::uint64_t count) {
    return chance::Stream(chance::Stream(seed).next() + count).next();
}

// How many rooms a plan may have that is to be fitted into a lattice: one
// for every five places a room could be, counting two floors to a room, and
// never fewer than the smallest plan has.
constexpr std::size_t rooms_for(Lattice lattice) {
    const std::int32_t places = lattice.east * lattice.south * (lattice.floors / 2);
    return static_cast<std::size_t>(std::clamp(places / 5, 2, 24));
}

// One piece by itself in rock, and the circuit that tries all its paths.
world::Level piece_trial(const RoomPiece& piece, world::Cell low) {
    Carver carver(low);
    carve_piece(carver, piece, {});
    const world::Cell edge = {8, 0, 8};
    const world::Cell high = {piece.size.x * kPitch, (piece.size.y * kStorey) + kRoof,
                              piece.size.z * kPitch};
    carver.rock({
        .low = world::Cell(0, -kFooting, 0) - edge,
        .size = high + edge + edge + world::Cell(0, kFooting, 0),
    });
    carver.dungeon().start = carver.position(piece.hub);
    carver.visit(piece.hub);
    for (const std::vector<world::Cell>& path : piece.paths) {
        for (std::size_t at = path.size() - 1; at > 0; --at) {
            carver.visit(path.at(at - 1));
        }
        for (std::size_t at = 1; at < path.size(); ++at) {
            carver.visit(path.at(at));
        }
    }
    for (const world::Cell key : piece.keys) {
        carver.visit(key);
        carver.visit(piece.hub);
    }
    for (std::size_t at = 0; at < piece.gold.size(); ++at) {
        const bool last = at + 1 == piece.gold.size();
        carver.visit(piece.gold.at(at) + world::Cell(0, last ? kGoldHigh : 0, 0));
    }
    carver.dungeon().places_to_gold = carver.dungeon().circuit.size();
    return std::move(carver.dungeon());
}

} // namespace

world::Position made_mouth(const world::Box& envelope) {
    return position_of(envelope.low + mouth_of(lattice_of(envelope)));
}

world::Box cutting_air(const world::Box& envelope, const Cutting& cutting) {
    const world::Cell mouth = envelope.low + mouth_of(lattice_of(envelope));
    const std::int32_t rim =
        cutting.rims.empty() ? mouth.y + 1 : *std::ranges::max_element(cutting.rims);
    return {
        .low = {envelope.low.x - cutting.length, mouth.y, mouth.z - kTrenchReach},
        .size = {cutting.length, rim - mouth.y, 2 * kTrenchReach},
    };
}

MadeDungeon made_dungeon(std::uint64_t seed, const world::Box& envelope) {
    return made_in(seed, envelope, std::nullopt);
}

MadeDungeon made_dungeon(std::uint64_t seed, const world::Box& envelope, const Cutting& cutting) {
    check_cutting(envelope, cutting);
    return made_in(seed, envelope, cutting);
}

world::Level made_outside(const world::Box& envelope, const Cutting& cutting) {
    check_cutting(envelope, cutting);
    Carver carver(envelope.low);
    cut(carver, envelope, cutting);
    carver.bare();
    return std::move(carver.dungeon());
}

namespace {

MadeDungeon made_in(std::uint64_t seed, const world::Box& envelope,
                    const std::optional<Cutting>& cutting) {
    const Lattice lattice = lattice_of(envelope);
    if (lattice.east < 2 || lattice.south < 1 || lattice.floors < 5 ||
        lattice.floors > kMostEnvelopeFloors || lattice.east > kMostEnvelopeColumns ||
        lattice.south > kMostEnvelopeColumns) {
        throw std::invalid_argument("an envelope is too small or too big for a dungeon");
    }
    const std::size_t most_rooms = rooms_for(lattice);
    const std::size_t least_rooms = std::min<std::size_t>(most_rooms, 3);
    std::uint32_t tries = 0;
    // Plan after plan, each allowed fewer rooms than the last, down to three
    // for the last of them; and after those the smallest, over and over.
    for (std::uint32_t plans = 0;; ++plans) {
        if (plans > kPlans + 64) {
            throw std::logic_error("the smallest plan of a dungeon did not fit");
        }
        const std::size_t rooms =
            most_rooms -
            (((most_rooms - least_rooms) * std::min(plans, kPlans - 1)) / (kPlans - 1));
        const Plan plan = plans < kPlans ? made_plan(seed_for(seed, plans), rooms) : first_plan();
        for (std::uint32_t fit = 0; fit < kFitsPerPlan; ++fit) {
            tries += 1;
            chance::Stream chance(seed_for(seed, (1ULL << 32U) + tries));
            const std::optional<Layout> layout = Fitter(plan, lattice, chance).fit();
            if (layout) {
                Maker maker(plan, *layout, envelope, cutting);
                world::Level dungeon = maker.make();
                return {
                    .dungeon = std::move(dungeon),
                    .plan = plan,
                    .pieces = maker.pieces(),
                    .tries = tries,
                    .drops = maker.drops(),
                    .doors = maker.doors(),
                };
            }
        }
    }
}

} // namespace

std::vector<world::Level> room_piece_trials(world::Cell low) {
    std::vector<world::Level> trials;
    for (const RoomPiece& piece : room_pieces()) {
        trials.push_back(piece_trial(piece, low));
    }
    return trials;
}

} // namespace dungeon
