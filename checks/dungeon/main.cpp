// Checks dungeons: the first one, which is made by hand, the plans and room
// designs of the scripts in assets/dungeon, and the dungeons they generate.

#include "assets/assets.h"
#include "common/check.h"
#include "common/level_objects.h"
#include "dungeon/first.h"
#include "dungeon/generator.h"
#include "logging/logging.h"
#include "lua.h"
#include "script/machine.h"
#include "work/work.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using check::expect;
using world::Cell;
using world::Position;
using world::Sector;
using world::Vec3;

bool is_same(Vec3 a, Vec3 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

bool is_same(const Position& a, const Position& b) {
    return a.sector == b.sector && is_same(a.offset, b.offset);
}

// The first dungeon, made in two places.
void check_first_dungeon() {
    const Cell shift = world::get_first_cell(Sector(60'000, -5, -40'000));
    const world::Level here = dungeon::make_first_dungeon(dungeon::kFirstDungeonBase);
    const world::Level there = dungeon::make_first_dungeon(dungeon::kFirstDungeonBase + shift);
    bool same_pieces = here.pieces.size() == there.pieces.size();
    for (std::size_t i = 0; same_pieces && i < here.pieces.size(); ++i) {
        const world::Piece& a = here.pieces.at(i);
        const world::Piece& b = there.pieces.at(i);
        same_pieces = a.shape == b.shape && a.surface == b.surface && a.high_side == b.high_side &&
                      a.size == b.size && a.rotation == b.rotation &&
                      world::get_cell(a.position) + shift == world::get_cell(b.position) &&
                      is_same(a.position.offset, b.position.offset);
    }
    expect(same_pieces, "a dungeon moved by whole sectors has the same pieces");
    expect(is_same(here.start.offset, there.start.offset),
           "a moved dungeon has the same start offset");

    bool sized = true;
    std::size_t overlaps = 0;
    for (std::size_t i = 0; i < here.pieces.size(); ++i) {
        const world::Vec3 size = here.pieces.at(i).size;
        sized = sized && size.x > 0.0F && size.y > 0.0F && size.z > 0.0F;
        for (std::size_t j = i + 1; j < here.pieces.size(); ++j) {
            overlaps += world::is_overlapping(here.pieces.at(i), here.pieces.at(j)) ? 1 : 0;
        }
    }
    expect(sized, "every piece has a size");
    expect(overlaps == 0, "no two pieces overlap");

    std::set<Sector> sectors;
    for (const world::Piece& piece : here.pieces) {
        const world::Bounds bounds = world::get_bounds(piece);
        sectors.insert(bounds.low.sector);
        sectors.insert(
            world::add_offset(bounds.low, bounds.size - world::Vec3(0.25F, 0.25F, 0.25F)).sector);
    }
    expect(sectors.contains(Sector(3, 0, -2)) && sectors.contains(Sector(4, 0, -2)) &&
               sectors.contains(Sector(3, -1, -2)) && sectors.contains(Sector(4, -1, -2)),
           "the first dungeon spans four sectors");

    const auto spaces_at = [&here](const world::Position& feet) {
        const world::Position middle = world::add_offset(feet, {0.0F, 0.8F, 0.0F});
        return std::ranges::count_if(here.spaces, [&middle](const world::Space& space) {
            return world::is_inside(space, middle);
        });
    };
    expect(spaces_at(here.start) == 0, "the start is not in any space");
    expect(here.spaces.size() == 9 && here.open_space_count == 2 &&
               !world::is_open_to_sky(here, 6) && world::is_open_to_sky(here, 7) &&
               world::is_open_to_sky(here, 8),
           "there are nine spaces, and the last two are open to the sky");
    const float field = here.start.offset.y;
    bool placed = true;
    for (const world::Position& place : here.circuit) {
        const bool below = place.sector.y < here.start.sector.y || place.offset.y < field;
        placed = placed && spaces_at(place) == (below ? 1 : 0);
    }
    expect(placed, "each stop on the circuit is in one space or on the field");
    bool hollow = true;
    for (const world::Space& space : here.spaces) {
        for (const world::Box& box : space.boxes) {
            const world::Vec3 size = world::convert_to_metres(box.size);
            const world::Position top = world::add_offset(
                world::make_position(box.low), {size.x * 0.5F, size.y - 0.25F, size.z * 0.5F});
            hollow = hollow && count_solid_at(here, top) == 0;
        }
    }
    expect(hollow, "the top of every box of a space is empty");
}

// Boxes that only share a face do not overlap.
bool has_overlap(const world::Box& a, const world::Box& b) {
    const auto apart = [](std::int32_t a_low, std::int32_t a_size, std::int32_t b_low,
                          std::int32_t b_size) {
        return a_low + a_size <= b_low || b_low + b_size <= a_low;
    };
    return !apart(a.low.x, a.size.x, b.low.x, b.size.x) &&
           !apart(a.low.y, a.size.y, b.low.y, b.size.y) &&
           !apart(a.low.z, a.size.z, b.low.z, b.size.z);
}

// The results for a number of generated dungeons, each true if it held for all
// of them.
struct MadeChecks {
    bool pieces = true;
    bool spaces = true;
    bool apart = true;
    bool placed = true;
    bool hollow = true;
    bool circuit = true;
    bool way_out = true;
    bool locks = true;
    bool spawners = true;
    bool chests = true;
};

bool is_good(const MadeChecks& found) {
    return found.pieces && found.spaces && found.apart && found.placed && found.hollow &&
           found.circuit && found.way_out && found.locks && found.spawners && found.chests;
}

// The portal must stand in open air where the gold was, a metre before the last
// place, and lead to clear ground outside.
bool has_valid_way_out(const world::Level& dungeon) {
    const auto spaces_at = [&dungeon](const Position& place) {
        return std::ranges::count_if(dungeon.spaces, [&place](const world::Space& space) {
            return world::is_inside(space, place);
        });
    };
    const std::vector<world::Portal> portals = find_portals(dungeon);
    bool right = portals.size() == 1;
    for (const world::Portal& portal : portals) {
        const bool faces_east = portal.facing % 2U == 0;
        for (const float aside : {-0.9F, 0.0F, 0.9F}) {
            for (const float up :
                 {0.1F, world::kPortalHeight * 0.5F, world::kPortalHeight - 0.1F}) {
                const Position in = world::add_offset(
                    portal.position, faces_east ? Vec3{0.0F, up, aside} : Vec3{aside, up, 0.0F});
                right = right && spaces_at(in) == 1 && count_solid_at(dungeon, in) == 0;
            }
        }
        const Vec3 onto =
            world::get_offset(portal.position, dungeon.circuit.at(dungeon.positions_to_gold - 2));
        const Vec3 beyond =
            world::get_offset(portal.position, dungeon.circuit.at(dungeon.positions_to_gold - 1));
        const Position stood = world::add_offset(portal.to, {0.0F, 0.8F, 0.0F});
        right = right && std::abs(onto.x) < 0.01F && std::abs(onto.y) < 0.01F &&
                std::abs(onto.z) < 0.01F && std::abs(beyond.y) < 0.01F &&
                std::abs(std::hypot(beyond.x, beyond.z) - 1.0F) < 0.01F &&
                std::abs(faces_east ? beyond.z : beyond.x) < 0.01F && spaces_at(stood) == 0 &&
                world::is_inside(dungeon.sky, portal.to) && count_solid_at(dungeon, stood) == 0 &&
                count_solid_at(dungeon, world::add_offset(portal.to, {0.0F, -0.25F, 0.0F})) == 1;
    }
    return right;
}

// Rooms that touch need no passages between them.
void check_made(const dungeon::GeneratedDungeon& made, MadeChecks& found,
                bool do_rooms_touch = false) {
    const world::Level& dungeon = made.level;
    for (std::size_t i = 0; i < dungeon.pieces.size(); ++i) {
        const Vec3 size = dungeon.pieces.at(i).size;
        found.pieces = found.pieces && size.x > 0.0F && size.y > 0.0F && size.z > 0.0F;
        for (std::size_t j = i + 1; j < dungeon.pieces.size(); ++j) {
            found.pieces =
                found.pieces && !world::is_overlapping(dungeon.pieces.at(i), dungeon.pieces.at(j));
        }
    }

    found.spaces = found.spaces &&
                   // The rooms, at least one passage less than that, and two ways in.
                   dungeon.spaces.size() >= made.room_names.size() + 2 +
                                                (do_rooms_touch ? 0 : made.room_names.size() - 1) &&
                   dungeon.open_space_count == 1;
    std::vector<world::Box> boxes;
    for (const world::Space& space : dungeon.spaces) {
        found.spaces = found.spaces && !space.boxes.empty();
        boxes.insert(boxes.end(), space.boxes.begin(), space.boxes.end());
    }
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        for (std::size_t j = i + 1; j < boxes.size(); ++j) {
            found.apart = found.apart && !has_overlap(boxes.at(i), boxes.at(j));
        }
    }

    const auto spaces_at = [&dungeon](const Position& feet) {
        const Position middle = world::add_offset(feet, {0.0F, 0.8F, 0.0F});
        return std::ranges::count_if(dungeon.spaces, [&middle](const world::Space& space) {
            return world::is_inside(space, middle);
        });
    };
    found.placed = found.placed && spaces_at(dungeon.start) == 0;
    for (const Position& place : dungeon.circuit) {
        const bool below = world::get_offset(dungeon.start, place).y < -0.25F;
        found.placed = found.placed && spaces_at(place) == (below ? 1 : 0) &&
                       count_solid_at(dungeon, world::add_offset(place, {0.0F, 0.8F, 0.0F})) == 0;
    }
    for (const world::Box& box : boxes) {
        const Vec3 size = world::convert_to_metres(box.size);
        const Position top = world::add_offset(world::make_position(box.low),
                                               {size.x * 0.5F, size.y - 0.25F, size.z * 0.5F});
        found.hollow = found.hollow && count_solid_at(dungeon, top) == 0;
    }

    found.circuit = found.circuit && dungeon.circuit.size() >= 4 &&
                    dungeon.positions_to_gold + 1 == dungeon.circuit.size() &&
                    is_same(dungeon.circuit.back(), dungeon.start);

    found.way_out = found.way_out && has_valid_way_out(dungeon);
}

// The key must lie on a floor, in one space.
bool is_key_in_place(const world::Level& dungeon, const Position& at) {
    const Position key = world::add_offset(at, {0.0F, 0.8F, 0.0F});
    const auto spaces = std::ranges::count_if(
        dungeon.spaces, [&key](const world::Space& space) { return world::is_inside(space, key); });
    // Looks a little to one side, as the key may lie on the line between two
    // blocks.
    return spaces == 1 && count_solid_at(dungeon, key) == 0 &&
           count_solid_at(dungeon, world::add_offset(at, {0.1F, -0.25F, 0.1F})) == 1;
}

// Each lock must have its door in one space, facing away from the side that needs the
// keys. Each key has its own number, and belongs to a lock.
void check_made_locks(const dungeon::GeneratedDungeon& made, MadeChecks& found) {
    const world::Level& dungeon = made.level;
    const auto spaces_at = [&dungeon](const Position& point) {
        return std::ranges::count_if(dungeon.spaces, [&point](const world::Space& space) {
            return world::is_inside(space, point);
        });
    };
    std::map<double, Position> doors;
    std::vector<double> keys;
    for (const world::LevelObject& content : dungeon.objects) {
        if (content.kind != "lock") {
            continue;
        }
        const auto* first = find_object_value<double>(content, "lock");
        const auto* count = find_object_value<double>(content, "lock_count");
        const auto* size = find_object_value<Vec3>(content, "door_size");
        const auto* into = find_object_value<Vec3>(content, "into");
        if (size == nullptr || into == nullptr || (first == nullptr) != (count == nullptr)) {
            found.locks = false;
            continue;
        }
        const std::size_t locks = count != nullptr ? static_cast<std::size_t>(*count) : 0;
        for (std::size_t index = 0; index < locks; ++index) {
            const double lock = *first + static_cast<double>(index);
            found.locks = doors.emplace(lock, content.position).second && found.locks;
        }
        const Position door = world::add_offset(content.position, *size * 0.5F);
        found.locks = found.locks && size->x > 0.0F && size->y > 0.0F && size->z > 0.0F &&
                      spaces_at(door) == 1 && count_solid_at(dungeon, door) == 0;
        const auto measure_along = [&](const Position& point) {
            const Vec3 to = world::get_offset(door, point);
            return (to.x * into->x) + (to.z * into->z);
        };
        found.locks =
            found.locks && std::ranges::any_of(made.doors, [&](const auto& sides) {
                const float before = measure_along(sides.at(0));
                return before < 0.0F && before > -10.0F && measure_along(sides.at(1)) > 0.0F;
            });
    }
    for (const world::LevelObject& content : dungeon.objects) {
        if (content.kind != "key_place") {
            continue;
        }
        const auto* number = find_object_value<double>(content, "lock");
        const auto* offset = find_object_value<Vec3>(content, "door_offset");
        const auto door = number != nullptr ? doors.find(*number) : doors.end();
        if (door == doors.end() || offset == nullptr) {
            found.locks = false;
            continue;
        }
        keys.push_back(*number);
        found.locks = found.locks && is_key_in_place(dungeon, content.position) &&
                      is_same(world::add_offset(content.position, *offset), door->second);
    }
    std::ranges::sort(keys);
    std::vector<double> locks(doors.size());
    std::ranges::generate(locks, [next = 0.0] mutable { return next++; });
    found.locks = found.locks && keys == locks;
}

// Returns the number of chests, or nothing if one is in the wrong place. The goal
// is the second space and has one, and no other room has a chest and a key.
std::optional<std::size_t> count_chests(const dungeon::GeneratedDungeon& made,
                                        std::ptrdiff_t most_in_room = 1) {
    const world::Level& dungeon = made.level;
    std::vector<std::size_t> rooms_with_chest;
    std::vector<std::size_t> rooms_with_key;
    const auto find_room = [&](const Position& at) {
        const auto found = std::ranges::find_if(
            dungeon.spaces, [&](const world::Space& space) { return world::is_inside(space, at); });
        return static_cast<std::size_t>(found - dungeon.spaces.begin());
    };
    for (const world::LevelObject& content : dungeon.objects) {
        if (content.kind == "key_place") {
            rooms_with_key.push_back(
                find_room(world::add_offset(content.position, {0.0F, 0.8F, 0.0F})));
        }
        const auto* size = find_object_value<Vec3>(content, "box");
        if (content.kind != "chest" || size == nullptr) {
            continue;
        }
        const Position middle = world::add_offset(content.position, *size * 0.5F);
        const Position below = world::add_offset(middle, {0.1F, -(size->y * 0.5F) - 0.25F, 0.1F});
        if (count_solid_at(dungeon, middle) != 0 || count_solid_at(dungeon, below) != 1) {
            return std::nullopt;
        }
        rooms_with_chest.push_back(find_room(middle));
    }
    const bool right = std::ranges::count(rooms_with_chest, 1U) == 1 &&
                       std::ranges::none_of(rooms_with_chest, [&](std::size_t room) {
                           return room == 0 || room >= made.room_names.size() ||
                                  std::ranges::count(rooms_with_chest, room) > most_in_room ||
                                  std::ranges::contains(rooms_with_key, room);
                       });
    return right ? std::optional(rooms_with_chest.size()) : std::nullopt;
}

// Returns true if every room but the start has a spawner. The spaces begin with
// the rooms, and the start is the first.
bool has_spawners(const dungeon::GeneratedDungeon& made) {
    for (std::size_t room = 0; room < made.room_names.size(); ++room) {
        const bool found =
            std::ranges::any_of(made.level.objects, [&](const world::LevelObject& object) {
                return object.kind == "spawner" &&
                       world::is_inside(made.level.spaces.at(room),
                                        world::add_offset(object.position, {0.0F, 0.8F, 0.0F}));
            });
        if (found == (room == 0)) {
            return false;
        }
    }
    return true;
}

void check_made_objects(const dungeon::GeneratedDungeon& made, MadeChecks& found,
                        std::ptrdiff_t most_chests_in_room = 1) {
    check_made_locks(made, found);
    found.spawners = found.spawners && has_spawners(made);
    found.chests = found.chests && count_chests(made, most_chests_in_room).has_value();
}

// Prints what a script in checks/dungeon found, which it returns as a list.
void check_script(const script::Machine& machine, const char* name) {
    lua_State* L = machine.get_state();
    machine.run(std::string("../../checks/dungeon/") + name);
    machine.call(0, 1);
    const int count = lua_objlen(L, -1);
    expect(count > 0, "a script of checks finds something to check");
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, -1, i);
        lua_getfield(L, -1, "ok");
        lua_getfield(L, -2, "what");
        expect(lua_toboolean(L, -2) != 0, lua_tostring(L, -1));
        lua_pop(L, 3);
    }
    lua_pop(L, 1);
}

void check_scripts() {
    static const logging::Tag kLog("dungeoncheck");
    const script::Machine machine(kLog, assets::find("dungeon"), "@dungeon");
    check_script(machine, "plan_checks");
    check_script(machine, "room_checks");
}

void check_room_samples() {
    bool placed = true;
    const std::vector<dungeon::RoomSample> samples =
        dungeon::make_room_samples(dungeon::kFirstDungeonBase);
    for (const auto& [name, sample] : samples) {
        placed = placed && sample.spaces.size() == 1 && sample.circuit.size() > 2;
        for (const Position& place : sample.circuit) {
            const Position middle = world::add_offset(place, {0.0F, 0.8F, 0.0F});
            placed = placed && world::is_inside(sample.spaces.front(), middle) &&
                     count_solid_at(sample, middle) == 0;
        }
    }
    expect(placed && samples.size() >= 7, "each room design has a circuit of places to stand on");
}

// Only the pieces that are wholly outside the envelope.
std::vector<world::Piece> find_pieces_outside(const world::Level& dungeon,
                                              const world::Box& envelope) {
    std::vector<world::Piece> outside;
    const Vec3 size = world::convert_to_metres(envelope.size);
    for (const world::Piece& piece : dungeon.pieces) {
        const world::Bounds bounds = world::get_bounds(piece);
        const Vec3 low = world::get_offset(world::make_position(envelope.low), bounds.low);
        const Vec3 high = low + bounds.size;
        const bool apart = high.x <= 0.0F || high.y <= 0.0F || high.z <= 0.0F || low.x >= size.x ||
                           low.y >= size.y || low.z >= size.z;
        if (apart) {
            outside.push_back(piece);
        }
    }
    return outside;
}

// A dungeon must stay in its envelope, and look the same outside it for every
// seed.
void check_made_envelopes() {
    const world::Box envelope = dungeon::make_envelope("dungeon", dungeon::kFirstDungeonBase);
    const dungeon::GeneratedDungeon first = dungeon::generate_dungeon("dungeon", 1, envelope);
    bool within = true;
    bool same_outside = true;
    for (std::uint64_t seed = 1; seed <= 32; ++seed) {
        const dungeon::GeneratedDungeon made = dungeon::generate_dungeon("dungeon", seed, envelope);
        const world::Level& dungeon = made.level;
        for (std::size_t space = 0; space + dungeon.open_space_count < dungeon.spaces.size();
             ++space) {
            for (const world::Box& box : dungeon.spaces.at(space).boxes) {
                const Cell low = box.low - envelope.low;
                const Cell high = low + box.size;
                within = within && low.x >= 0 && low.y >= 0 && low.z >= 0 &&
                         high.x <= envelope.size.x && high.y <= envelope.size.y &&
                         high.z <= envelope.size.z;
            }
        }
        const world::Box& trench = dungeon.spaces.back().boxes.front();
        const world::Box& first_trench = first.level.spaces.back().boxes.front();
        same_outside =
            same_outside && is_same(dungeon.start, first.level.start) &&
            is_same(find_portals(dungeon).front().to, find_portals(first.level).front().to) &&
            trench.low == first_trench.low && trench.size == first_trench.size &&
            is_same(dungeon.circuit.front(), first.level.circuit.front());
    }
    expect(within, "a dungeon's roofed air is all inside its envelope");
    expect(same_outside, "everything outside the envelope is the same for every seed");
    bool same_shell = true;
    const std::vector<world::Piece> shell = find_pieces_outside(first.level, envelope);
    for (std::uint64_t seed = 2; seed <= 16; ++seed) {
        const dungeon::GeneratedDungeon made = dungeon::generate_dungeon("dungeon", seed, envelope);
        const std::vector<world::Piece> other = find_pieces_outside(made.level, envelope);
        same_shell = same_shell && other.size() == shell.size();
        for (std::size_t i = 0; same_shell && i < shell.size(); ++i) {
            same_shell = is_same(shell.at(i).position, other.at(i).position) &&
                         shell.at(i).size == other.at(i).size &&
                         shell.at(i).shape == other.at(i).shape;
        }
    }
    expect(same_shell && shell.size() > 4,
           "the rock outside the envelope has the same pieces for every seed");
    const world::Box& trench = first.level.spaces.back().boxes.front();
    const Vec3 to_mouth = world::get_offset(
        world::make_position(trench.low + Cell(trench.size.x, 0, trench.size.z / 2)),
        dungeon::get_entrance(envelope));
    expect(to_mouth == Vec3(), "the entrance is in the west face, at the place the envelope gives");

    // A shaft, a gallery, the smallest envelope, and some that are deep for
    // their width.
    const std::array shapes = {
        Cell(2, 16, 2), Cell(8, 5, 1),  Cell(2, 5, 1),
        Cell(6, 10, 3), Cell(4, 16, 4), Cell(3, 31, 3),
    };
    MadeChecks found;
    bool fitted = true;
    std::size_t most_rooms = 0;
    std::size_t least_rooms = 99;
    for (const Cell shape : shapes) {
        const Cell size(shape.x * dungeon::kColumnCells, shape.y * dungeon::kFloorCells,
                        shape.z * dungeon::kColumnCells);
        const world::Box other = {.low = dungeon::kFirstDungeonBase, .size = size};
        for (std::uint64_t seed = 1; seed <= 12; ++seed) {
            const dungeon::GeneratedDungeon made =
                dungeon::generate_dungeon("dungeon", seed, other);
            check_made(made, found);
            check_made_objects(made, found);
            most_rooms = std::max(most_rooms, made.room_names.size());
            least_rooms = std::min(least_rooms, made.room_names.size());
            fitted = fitted && made.attempt < 24 * 8;
        }
    }
    expect(fitted && is_good(found), "envelopes of other shapes give valid dungeons");
    expect(least_rooms == 2 && most_rooms > 8, "a larger envelope gives a larger dungeon");
    const auto refused = [](Cell size) {
        try {
            static_cast<void>(dungeon::generate_dungeon(
                "dungeon", 1, {.low = dungeon::kFirstDungeonBase, .size = size}));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    expect(refused({40, 64, 160}), "an envelope that is too small is refused");
    expect(refused({160, 32 * dungeon::kFloorCells, 160}) &&
               !refused({160, dungeon::kMaxEnvelopeFloors * dungeon::kFloorCells, 160}),
           "an envelope with more than the maximum number of floors is refused, and one with "
           "exactly that many is not");
}

// A crypt has the same rooms for every seed, but not the same layout. The great
// tomb is the lowest room.
void check_crypts() {
    MadeChecks found;
    bool same_rooms = true;
    bool lowest = true;
    std::uint32_t most_attempts = 0;
    std::set<std::size_t> piece_counts;
    const world::Box envelope = dungeon::make_envelope("crypt", dungeon::kFirstDungeonBase);
    for (std::uint64_t seed = 1; seed <= 24; ++seed) {
        const dungeon::GeneratedDungeon made = dungeon::generate_dungeon("crypt", seed, envelope);
        check_made(made, found);
        check_made_objects(made, found);
        same_rooms =
            same_rooms && made.room_names.size() == 25 && made.doors.size() == 3 &&
            count_barred_doors(made.level) == 1 &&
            std::ranges::count(made.level.objects, "bind_point", &world::LevelObject::kind) == 1;
        const world::Space& goal = made.level.spaces.at(1);
        for (std::size_t room = 0; room < made.room_names.size(); ++room) {
            lowest = lowest &&
                     made.level.spaces.at(room).boxes.front().low.y >= goal.boxes.front().low.y;
        }
        most_attempts = std::max(most_attempts, made.attempt);
        piece_counts.insert(made.level.pieces.size());
    }
    expect(is_good(found), "crypts are valid dungeons");
    expect(same_rooms, "a crypt has 25 rooms, two locked doors, a barred one and a bind point");
    expect(lowest, "the great tomb is the lowest room of a crypt");
    expect(piece_counts.size() > 12, "crypts have different layouts");
    expect(most_attempts < 200, "a layout for a crypt is found soon");
}

// Made by hand, so one seed is enough.
void check_stacked_dungeon() {
    MadeChecks found;
    const world::Box envelope = dungeon::make_envelope("stacked", dungeon::kFirstDungeonBase);
    const dungeon::GeneratedDungeon made = dungeon::generate_dungeon("stacked", 1, envelope);
    check_made(made, found, true);
    check_made_objects(made, found, 2);
    expect(is_good(found), "the stacked dungeon is a valid dungeon");
}

void check_chasms() {
    MadeChecks found;
    std::set<std::size_t> piece_counts;
    const world::Box envelope = dungeon::make_envelope("chasm", dungeon::kFirstDungeonBase);
    for (std::uint64_t seed = 1; seed <= 24; ++seed) {
        const dungeon::GeneratedDungeon made = dungeon::generate_dungeon("chasm", seed, envelope);
        check_made(made, found, true);
        check_made_objects(made, found);
        piece_counts.insert(made.level.pieces.size());
    }
    expect(is_good(found), "dungeons around a chasm are valid");
    expect(piece_counts.size() > 12, "dungeons around a chasm differ");
}

// Ignores the spaces that are open to the sky.
bool has_one_over_another(const world::Level& dungeon) {
    std::vector<world::Box> boxes;
    for (std::size_t space = 0; space + dungeon.open_space_count < dungeon.spaces.size(); ++space) {
        const std::vector<world::Box>& of = dungeon.spaces.at(space).boxes;
        boxes.insert(boxes.end(), of.begin(), of.end());
    }
    const auto over = [](const world::Box& a, const world::Box& b) {
        return a.low.x < b.low.x + b.size.x && b.low.x < a.low.x + a.size.x &&
               a.low.z < b.low.z + b.size.z && b.low.z < a.low.z + a.size.z &&
               a.low.y >= b.low.y + b.size.y;
    };
    return std::ranges::any_of(boxes, [&](const world::Box& a) {
        return std::ranges::any_of(boxes, [&](const world::Box& b) { return over(a, b); });
    });
}

void check_made_dungeons() {
    MadeChecks found;
    int refitted = 0;
    int stacked = 0;
    int with_more_chests = 0;
    for (std::uint64_t seed = 1; seed <= 64; ++seed) {
        const dungeon::GeneratedDungeon made = dungeon::generate_dungeon(
            "dungeon", seed, dungeon::make_envelope("dungeon", dungeon::kFirstDungeonBase));
        check_made(made, found);
        check_made_objects(made, found);
        with_more_chests += count_chests(made).value_or(0) > 1 ? 1 : 0;
        stacked += has_one_over_another(made.level) ? 1 : 0;
        refitted += made.attempt < 24 ? 0 : 1;
    }
    expect(found.pieces, "every piece of a dungeon has a size, and no two overlap");
    expect(found.spaces,
           "a dungeon has a space for each room, passage and entrance, none with too many boxes");
    expect(found.apart, "the boxes of a dungeon's spaces do not overlap");
    expect(found.placed, "each stop on a dungeon's circuit is in one space or on the field");
    expect(found.hollow, "the top of every box of a space is empty");
    expect(found.circuit,
           "a dungeon's circuit reaches the gold and ends at the start, and its drops are listed");
    expect(found.way_out, "the gold is a way out, to a place to stand on the field");
    expect(found.locks, "each lock has a door in a passage and a key on a floor");
    expect(found.spawners, "every room of a dungeon but the first has a spawner");
    expect(found.chests && with_more_chests > 5 && with_more_chests < 64,
           "a dungeon has a chest at its goal, and some have more, in rooms without a key");
    expect(refitted <= 3, "nearly every dungeon has a layout for its first plan");
    expect(stacked > 0 && stacked < 64,
           "some dungeons have one space above another, and some do not");
    check_made_envelopes();

    const Cell shift = world::get_first_cell(Sector(60'000, -5, -40'000));
    bool repeats = true;
    bool moves = true;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        const dungeon::GeneratedDungeon here = dungeon::generate_dungeon(
            "dungeon", seed, dungeon::make_envelope("dungeon", dungeon::kFirstDungeonBase));
        const dungeon::GeneratedDungeon again = dungeon::generate_dungeon(
            "dungeon", seed, dungeon::make_envelope("dungeon", dungeon::kFirstDungeonBase));
        const dungeon::GeneratedDungeon there = dungeon::generate_dungeon(
            "dungeon", seed, dungeon::make_envelope("dungeon", dungeon::kFirstDungeonBase + shift));
        repeats = repeats && here.room_names == again.room_names &&
                  here.level.pieces.size() == again.level.pieces.size() &&
                  here.level.circuit.size() == again.level.circuit.size();
        moves = moves && here.level.pieces.size() == there.level.pieces.size();
        for (std::size_t i = 0; repeats && moves && i < here.level.pieces.size(); ++i) {
            const world::Piece& a = here.level.pieces.at(i);
            const world::Piece& b = again.level.pieces.at(i);
            const world::Piece& c = there.level.pieces.at(i);
            repeats = a.shape == b.shape && a.surface == b.surface && a.high_side == b.high_side &&
                      a.size == b.size && is_same(a.position, b.position);
            moves = a.shape == c.shape && a.size == c.size &&
                    world::get_cell(a.position) + shift == world::get_cell(c.position) &&
                    is_same(a.position.offset, c.position.offset);
        }
    }
    expect(repeats, "a seed always gives the same dungeon");
    expect(moves, "a dungeon is the same at every place");
    const dungeon::GeneratedDungeon one = dungeon::generate_dungeon(
        "dungeon", 1, dungeon::make_envelope("dungeon", dungeon::kFirstDungeonBase));
    const dungeon::GeneratedDungeon two = dungeon::generate_dungeon(
        "dungeon", 2, dungeon::make_envelope("dungeon", dungeon::kFirstDungeonBase));
    expect(one.room_names != two.room_names || one.level.pieces.size() != two.level.pieces.size(),
           "another seed gives another dungeon");
}

// An error in a script stops the game, so this makes many dungeons, in the
// background as the game does. Each thread has its own state of the scripts.
void check_many_dungeons() {
    const world::Box envelope = dungeon::make_envelope("dungeon", dungeon::kFirstDungeonBase);
    const auto make_some = [envelope](std::uint64_t first) {
        std::vector<std::size_t> sizes;
        for (std::uint64_t seed = first; seed < first + 100; ++seed) {
            const dungeon::GeneratedDungeon made =
                dungeon::generate_dungeon("dungeon", seed, envelope);
            sizes.push_back(made.level.pieces.size() + (std::size_t{1000} * made.attempt));
        }
        return sizes;
    };
    std::vector<work::Task<std::vector<std::size_t>>> tasks;
    for (std::uint64_t first = 0; first < 2000; first += 100) {
        tasks.push_back(work::start_task([make_some, first] { return make_some(first); }));
    }
    const std::vector<std::size_t> here = make_some(0);
    bool full = true;
    for (std::size_t index = 0; index < tasks.size(); ++index) {
        const std::vector<std::size_t> sizes = tasks.at(index).take();
        full = full && sizes.size() == 100;
        expect(index != 0 || sizes == here, "every thread makes the same dungeons");
    }
    expect(full, "a dungeon can be made from each of two thousand seeds");
}

} // namespace

int main() {
    return check::run_checks([] {
        check_first_dungeon();
        check_scripts();
        check_room_samples();
        check_made_dungeons();
        check_crypts();
        check_stacked_dungeon();
        check_chasms();
        check_many_dungeons();
        return check::print_summary("ersatsz-dungeoncheck");
    });
}
