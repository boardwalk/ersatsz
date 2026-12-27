// Checks how the engine makes a dungeon from what a script says is in it: the rock
// around it, the way in and the way out. The script is that of checks/small_game. Also
// checks the first dungeon, which is made by hand. Run it from the repository's root.

#include "assets/assets.h"
#include "common/check.h"
#include "common/level_objects.h"
#include "common/scripts.h"
#include "dungeon/first.h"
#include "dungeon/generator.h"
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
};

bool is_good(const MadeChecks& found) {
    return found.pieces && found.spaces && found.apart && found.placed && found.hollow &&
           found.circuit && found.way_out;
}

// The portal must stand in open air at the end of the walk inside, a metre before its
// last place, and lead to clear ground outside.
bool has_valid_way_out(const world::Level& dungeon) {
    const auto spaces_at = [&dungeon](const Position& place) {
        return std::ranges::count_if(dungeon.spaces, [&place](const world::Space& space) {
            return world::is_inside(space, place);
        });
    };
    const std::vector<world::Portal> portals = find_portals(dungeon);
    bool right = portals.size() == 1;
    for (const world::Portal& portal : portals) {
        const Vec3 sideways(-portal.facing.z, 0.0F, portal.facing.x);
        for (const float aside : {-0.9F, 0.0F, 0.9F}) {
            for (const float up :
                 {0.1F, world::kPortalHeight * 0.5F, world::kPortalHeight - 0.1F}) {
                const Position in =
                    world::add_offset(portal.position, (sideways * aside) + Vec3(0.0F, up, 0.0F));
                right = right && spaces_at(in) == 1 && count_solid_at(dungeon, in) == 0;
            }
        }
        const Vec3 onto =
            world::get_offset(portal.position, dungeon.circuit.at(dungeon.circuit.size() - 3));
        const Vec3 beyond =
            world::get_offset(portal.position, dungeon.circuit.at(dungeon.circuit.size() - 2));
        const Position stood = world::add_offset(portal.to, {0.0F, 0.8F, 0.0F});
        right = right && std::abs(onto.x) < 0.01F && std::abs(onto.y) < 0.01F &&
                std::abs(onto.z) < 0.01F && std::abs(beyond.y) < 0.01F &&
                std::abs(std::hypot(beyond.x, beyond.z) - 1.0F) < 0.01F &&
                std::abs((beyond.x * sideways.x) + (beyond.z * sideways.z)) < 0.01F &&
                spaces_at(stood) == 0 && world::is_inside(dungeon.sky, portal.to) &&
                count_solid_at(dungeon, stood) == 0 &&
                count_solid_at(dungeon, world::add_offset(portal.to, {0.0F, -0.25F, 0.0F})) == 1;
    }
    return right;
}

void check_made(const dungeon::GeneratedDungeon& made, MadeChecks& found) {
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
                   // The room, its passage and the trench outside.
                   dungeon.spaces.size() == 3 && dungeon.open_space_count == 1;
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
                    is_same(dungeon.circuit.back(), dungeon.start);

    found.way_out = found.way_out && has_valid_way_out(dungeon);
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
    const world::Box envelope =
        dungeon::make_envelope(check::get_scripts(), "hall", dungeon::kFirstDungeonBase);
    const dungeon::GeneratedDungeon first =
        dungeon::generate_dungeon(check::get_scripts(), "hall", 1, envelope);
    bool within = true;
    bool same_outside = true;
    for (std::uint64_t seed = 1; seed <= 32; ++seed) {
        const dungeon::GeneratedDungeon made =
            dungeon::generate_dungeon(check::get_scripts(), "hall", seed, envelope);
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
        const dungeon::GeneratedDungeon made =
            dungeon::generate_dungeon(check::get_scripts(), "hall", seed, envelope);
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

    // A shaft, a gallery and the smallest envelope.
    MadeChecks found;
    for (const Cell shape : {Cell(2, 16, 2), Cell(8, 5, 1), Cell(2, 5, 1)}) {
        const Cell size(shape.x * dungeon::kColumnCells, shape.y * dungeon::kFloorCells,
                        shape.z * dungeon::kColumnCells);
        for (std::uint64_t seed = 1; seed <= 4; ++seed) {
            check_made(dungeon::generate_dungeon(check::get_scripts(), "hall", seed,
                                                 {.low = dungeon::kFirstDungeonBase, .size = size}),
                       found);
        }
    }
    expect(is_good(found), "envelopes of other shapes give valid dungeons");
    const auto refused = [](Cell size) {
        try {
            static_cast<void>(
                dungeon::generate_dungeon(check::get_scripts(), "hall", 1,
                                          {.low = dungeon::kFirstDungeonBase, .size = size}));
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

void check_made_dungeons() {
    MadeChecks found;
    for (std::uint64_t seed = 1; seed <= 16; ++seed) {
        check_made(dungeon::generate_dungeon(check::get_scripts(), "hall", seed,
                                             dungeon::make_envelope(check::get_scripts(), "hall",
                                                                    dungeon::kFirstDungeonBase)),
                   found);
    }
    expect(found.pieces, "every piece of a dungeon has a size, and no two overlap");
    expect(found.spaces, "a dungeon has a space for each room, passage and entrance");
    expect(found.apart, "the boxes of a dungeon's spaces do not overlap");
    expect(found.placed, "each stop on a dungeon's circuit is in one space or on the field");
    expect(found.hollow, "the top of every box of a space is empty");
    expect(found.circuit, "a dungeon's circuit reaches the way out and ends at the start");
    expect(found.way_out, "the way out leads to a place to stand on the field");
    check_made_envelopes();

    const Cell shift = world::get_first_cell(Sector(60'000, -5, -40'000));
    bool repeats = true;
    bool moves = true;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        const dungeon::GeneratedDungeon here = dungeon::generate_dungeon(
            check::get_scripts(), "hall", seed,
            dungeon::make_envelope(check::get_scripts(), "hall", dungeon::kFirstDungeonBase));
        const dungeon::GeneratedDungeon again = dungeon::generate_dungeon(
            check::get_scripts(), "hall", seed,
            dungeon::make_envelope(check::get_scripts(), "hall", dungeon::kFirstDungeonBase));
        const dungeon::GeneratedDungeon there =
            dungeon::generate_dungeon(check::get_scripts(), "hall", seed,
                                      dungeon::make_envelope(check::get_scripts(), "hall",
                                                             dungeon::kFirstDungeonBase + shift));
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
        check::get_scripts(), "hall", 1,
        dungeon::make_envelope(check::get_scripts(), "hall", dungeon::kFirstDungeonBase));
    const dungeon::GeneratedDungeon two = dungeon::generate_dungeon(
        check::get_scripts(), "hall", 2,
        dungeon::make_envelope(check::get_scripts(), "hall", dungeon::kFirstDungeonBase));
    expect(!is_same(find_portals(one.level).front().position,
                    find_portals(two.level).front().position),
           "another seed gives another dungeon");
}

// The game makes dungeons in the background, and each thread has its own state of the
// scripts.
void check_threads() {
    const world::Box envelope =
        dungeon::make_envelope(check::get_scripts(), "hall", dungeon::kFirstDungeonBase);
    const auto make_some = [envelope](std::uint64_t first) {
        std::vector<std::size_t> sizes;
        for (std::uint64_t seed = first; seed < first + 100; ++seed) {
            const dungeon::GeneratedDungeon made =
                dungeon::generate_dungeon(check::get_scripts(), "hall", seed, envelope);
            sizes.push_back(made.level.pieces.size() + (std::size_t{1000} * made.attempt));
        }
        return sizes;
    };
    std::vector<work::Task<std::vector<std::size_t>>> tasks;
    for (std::uint64_t first = 0; first < 800; first += 100) {
        tasks.push_back(work::start_task([make_some, first] { return make_some(first); }));
    }
    const std::vector<std::size_t> here = make_some(0);
    for (std::size_t index = 0; index < tasks.size(); ++index) {
        const std::vector<std::size_t> sizes = tasks.at(index).take();
        expect(index != 0 || sizes == here, "every thread makes the same dungeons");
    }
}

} // namespace

int main() {
    return check::run_checks([] {
        assets::use_game("checks/small_game");
        check_first_dungeon();
        check_made_dungeons();
        check_threads();
        return check::print_summary("ersatsz-dungeoncheck");
    });
}
