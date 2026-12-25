#include "dungeon/generator.h"

#include "dungeon/layout.h"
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
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace dungeon {

namespace {

// All measurements are in cells.
constexpr std::int32_t kRampLength = 2 * kFloorCells;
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
constexpr std::uint32_t kMaxAttempts = (kRandomPlans + 64) * kLayoutsPerPlan;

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
    for (const auto [length, top] : std::views::enumerate(cutting.wall_tops)) {
        const std::int32_t length_west = west + (static_cast<std::int32_t>(length) * kCuttingStep);
        const std::int32_t wall_top = top - origin.y;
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
        throw std::invalid_argument("a dungeon's cutting is too short, too steep or has no walls");
    }
}

// Turns a plan and its layout into a level.
class DungeonBuilder {
public:
    DungeonBuilder(const Plan& plan, const Layout& layout, const world::Box& envelope,
                   const std::optional<Cutting>& cutting, chance::Stream chance)
        : plan_(plan), layout_(layout), envelope_(envelope), lattice_(get_lattice(envelope)),
          cutting_(cutting), chance_(chance), builder_(envelope.low) {}

    world::Level build() {
        for (const PlacedRoom& room : layout_.rooms) {
            add_room(builder_, room.get_design(), get_origin(room));
        }
        for (std::size_t passage = 0; passage < plan_.passages.size(); ++passage) {
            add_passage(passage);
        }
        add_locks();
        add_spawners();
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
        add_exit_portal(exit);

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

    // At least one in every room but the start.
    void add_spawners() {
        for (std::size_t index = 0; index < layout_.rooms.size(); ++index) {
            if (index == kStartRoom) {
                continue;
            }
            const PlacedRoom& room = layout_.rooms.at(index);
            const std::vector<world::Cell>& places = room.get_design().spawners;
            const std::uint32_t count =
                1 + chance_.choose_below(static_cast<std::uint32_t>(places.size()));
            for (const world::Cell place : places | std::views::take(count)) {
                builder_.get_level().objects.push_back({
                    .kind = "spawner",
                    .position = builder_.get_position(get_cell_in_room(room, place)),
                    .values = {{"makes", std::string("baddie")}},
                });
            }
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

    void add_exit_portal(world::Cell destination) {
        const auto [previous, plinth_top] = get_gold_approach();
        const world::Cell direction = plinth_top - previous;
        builder_.get_level().objects.push_back(world::make_portal_object({
            .position = builder_.get_position(plinth_top),
            .facing =
                std::abs(direction.x) >= std::abs(direction.z) ? std::uint8_t{0} : std::uint8_t{1},
            .to = builder_.get_position(destination),
            .quarter_turns = 0,
        }));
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
    chance::Stream chance_;
    LevelBuilder builder_;
};

GeneratedDungeon generate(std::uint64_t seed, std::uint32_t first_attempt,
                          const world::Box& envelope, const std::optional<Cutting>& cutting);

// Gives each attempt its own seed.
constexpr std::uint64_t make_seed(std::uint64_t seed, std::uint64_t index) {
    return chance::Stream(chance::Stream(seed).get_next() + index).get_next();
}

// Allows one room for every five places, at two floors to a place.
constexpr std::size_t get_max_rooms(Lattice lattice) {
    const std::int32_t room_slots = lattice.east * lattice.south * (lattice.floors / 2);
    return static_cast<std::size_t>(std::clamp(room_slots / 5, 2, 24));
}

// Later plans get fewer rooms, down to three, and the last ones are the
// smallest plan.
Plan make_plan(std::uint64_t seed, std::uint32_t index, std::size_t max_rooms) {
    if (index >= kRandomPlans) {
        return make_smallest_plan();
    }
    const std::size_t min_rooms = std::min<std::size_t>(max_rooms, 3);
    const std::size_t fewer = ((max_rooms - min_rooms) * index) / (kRandomPlans - 1);
    return generate_plan(make_seed(seed, index), max_rooms - fewer);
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
    return generate(seed, 0, envelope, std::nullopt);
}

GeneratedDungeon generate_dungeon(std::uint64_t seed, const world::Box& envelope,
                                  const Cutting& cutting, std::uint32_t first_attempt) {
    check_cutting(envelope, cutting);
    return generate(seed, first_attempt, envelope, cutting);
}

world::Level make_exterior(const world::Box& envelope, const Cutting& cutting) {
    check_cutting(envelope, cutting);
    LevelBuilder builder(envelope.low);
    add_cutting(builder, envelope, cutting);
    builder.finish_without_rock();
    return std::move(builder.get_level());
}

namespace {

GeneratedDungeon generate(std::uint64_t seed, std::uint32_t first_attempt,
                          const world::Box& envelope, const std::optional<Cutting>& cutting) {
    const Lattice lattice = get_lattice(envelope);
    if (lattice.east < 2 || lattice.south < 1 || lattice.floors < 5 ||
        lattice.floors > kMaxEnvelopeFloors || lattice.east > kMaxEnvelopeColumns ||
        lattice.south > kMaxEnvelopeColumns) {
        throw std::invalid_argument("an envelope is too small or too big for a dungeon");
    }
    for (std::uint32_t attempt = first_attempt;; ++attempt) {
        if (attempt >= kMaxAttempts) {
            throw std::logic_error("the smallest plan of a dungeon has no layout");
        }
        const Plan plan = make_plan(seed, attempt / kLayoutsPerPlan, get_max_rooms(lattice));
        chance::Stream chance(make_seed(seed, (1ULL << 32U) + attempt));
        if (const std::optional<Layout> layout = find_layout(plan, lattice, chance)) {
            DungeonBuilder maker(plan, *layout, envelope, cutting, chance);
            world::Level dungeon = maker.build();
            return {
                .level = std::move(dungeon),
                .attempt = attempt,
                .plan = plan,
                .room_names = maker.get_room_names(),
                .drops = maker.find_drops(),
                .doors = maker.find_doors(),
            };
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
