#include "dungeon/generator.h"

#include "dungeon/interior.h"
#include "world/pieces.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace dungeon {

namespace {

// All measurements are in cells.
constexpr std::int32_t kTrenchHalfWidth = 4;
constexpr std::int32_t kRockAbove = 4;
constexpr std::int32_t kRockBelow = 8;
// Far enough that the camera stays over the field.
constexpr std::int32_t kRockAround = 56;
constexpr std::int32_t kExitOffset = 12;
constexpr std::int32_t kCuttingWall = 4;

// In floors. Leaves room for a start room three floors high.
constexpr std::int32_t kEntranceBelowTop = 3;

// Relative to the envelope, like all cells below.
constexpr world::Cell get_entrance_cell(const world::Box& envelope) {
    const std::int32_t floors = envelope.size.y / kFloorCells;
    const std::int32_t columns = envelope.size.z / kColumnCells;
    return {0, (floors - kEntranceBelowTop) * kFloorCells,
            ((columns / 2) * kColumnCells) + (kColumnCells / 2)};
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

    void add_part(const Part& part) {
        parts_.push_back(make_grid_piece(part.shape, get_world_box(part.box), world::Surface::Stone,
                                         part.high_side));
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

    void add_interior(const Interior& interior) {
        for (const std::vector<world::Box>& air : interior.spaces) {
            add_roofed_space(air);
        }
        for (const Part& part : interior.parts) {
            add_part(part);
        }
        for (const InteriorObject& object : interior.objects) {
            level_.objects.push_back({
                .kind = object.kind,
                .position = get_position(object.cell),
                .values = object.values,
            });
        }
        for (const world::Cell cell : interior.circuit) {
            level_.circuit.push_back(get_position(cell));
        }
    }

    void add_exit_portal(const Exit& exit, world::Cell destination) {
        // In the order of world::Side.
        static constexpr std::array<world::Vec3, 4> kDirections = {
            world::Vec3(1.0F, 0.0F, 0.0F),
            world::Vec3(0.0F, 0.0F, 1.0F),
            world::Vec3(-1.0F, 0.0F, 0.0F),
            world::Vec3(0.0F, 0.0F, -1.0F),
        };
        level_.objects.push_back(world::make_portal_object({
            .position = get_position(exit.cell),
            .facing = kDirections.at(static_cast<std::size_t>(exit.side)),
            .to = get_position(destination),
            .turn = 0.0F,
        }));
    }

    // Adds the walk outside: how to get to the entrance, and where the exit leads.
    void add_walk_outside(std::vector<world::Position> before, const world::Position& after) {
        before.insert(before.end(), level_.circuit.begin(), level_.circuit.end());
        before.push_back(after);
        level_.circuit = std::move(before);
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

void add_cutting(LevelBuilder& builder, const world::Box& envelope, const Cutting& cutting) {
    const world::Cell entrance = get_entrance_cell(envelope);
    const world::Cell origin = envelope.low;
    const std::int32_t ramp_top = cutting.ramp_top - origin.y;
    const std::int32_t highest_wall = *std::ranges::max_element(cutting.wall_tops) - origin.y;
    const std::int32_t west = -cutting.length;
    const std::int32_t bottom = entrance.y - kRockBelow;
    const std::int32_t roof = envelope.size.y;
    const auto add_stone = [&builder](world::Cell low, world::Cell wall_top,
                                      world::Shape shape = world::Shape::Box) {
        builder.add_part({
            .shape = shape,
            .box = {.low = low, .size = wall_top - low},
            .high_side = world::Side::West,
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
    const world::Cell entrance = envelope.low + get_entrance_cell(envelope);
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

// Puts a field over the envelope, and a trench down to the entrance.
void add_field(LevelBuilder& builder, const world::Box& envelope, const Exit& exit) {
    const world::Cell entrance = get_entrance_cell(envelope);
    const std::int32_t field = envelope.size.y + kRockAbove;
    const std::int32_t depth = field - entrance.y;
    const world::Box trench = {
        .low = {-2 * depth, entrance.y, entrance.z - kTrenchHalfWidth},
        .size = {2 * depth, depth, 2 * kTrenchHalfWidth},
    };
    builder.add_open_space(trench);
    builder.add_part({
        .shape = world::Shape::Ramp,
        .box = trench,
        .high_side = world::Side::West,
    });

    const world::Cell trench_top = {trench.low.x - 3, field, entrance.z};
    const world::Cell start = trench_top + world::Cell(-9, 0, 0);
    builder.add_exit_portal(exit, start + world::Cell(0, 0, -kExitOffset));

    const world::Cell low = {trench.low.x - kRockAround, -kRockBelow, -kRockAround};
    const world::Cell high = {envelope.size.x + kRockAround, field, envelope.size.z + kRockAround};
    builder.fill_with_rock({.low = low, .size = high - low},
                           world::Box{.low = {}, .size = envelope.size});

    builder.get_level().start = builder.get_position(start);
    builder.add_walk_outside({builder.get_position(trench_top)}, builder.get_position(start));
}

void add_cutting_exterior(LevelBuilder& builder, const world::Box& envelope, const Cutting& cutting,
                          const Exit& exit) {
    add_cutting(builder, envelope, cutting);
    const world::Cell destination = cutting.exit - envelope.low;
    builder.add_exit_portal(exit, destination);
    builder.fill_with_rock({.low = {}, .size = envelope.size},
                           world::Box{.low = {}, .size = envelope.size}, false);
    builder.get_level().start = cutting.approach;
    builder.add_walk_outside({cutting.approach}, builder.get_position(destination));
}

} // namespace

world::Position get_entrance(const world::Box& envelope) {
    return make_position(envelope.low + get_entrance_cell(envelope));
}

world::Box get_cutting_air(const world::Box& envelope, const Cutting& cutting) {
    const world::Cell entrance = envelope.low + get_entrance_cell(envelope);
    const std::int32_t highest_wall =
        cutting.wall_tops.empty() ? entrance.y + 1 : *std::ranges::max_element(cutting.wall_tops);
    return {
        .low = {envelope.low.x - cutting.length, entrance.y, entrance.z - kTrenchHalfWidth},
        .size = {cutting.length, highest_wall - entrance.y, 2 * kTrenchHalfWidth},
    };
}

world::Box make_envelope(const Kind& kind, world::Cell low) {
    return {
        .low = low,
        .size =
            {
                kind.shape.x * kColumnCells,
                kind.shape.y * kFloorCells,
                kind.shape.z * kColumnCells,
            },
    };
}

world::Level make_exterior(const world::Box& envelope, const Cutting& cutting) {
    check_cutting(envelope, cutting);
    LevelBuilder builder(envelope.low);
    add_cutting(builder, envelope, cutting);
    builder.finish_without_rock();
    return std::move(builder.get_level());
}

namespace {

RoomSample make_sample(const Interior& interior, world::Cell low) {
    LevelBuilder builder(low);
    builder.add_interior(interior);
    world::Cell size;
    for (const std::vector<world::Box>& air : interior.spaces) {
        for (const world::Box& box : air) {
            const world::Cell high = box.low + box.size;
            size = {std::max(size.x, high.x), std::max(size.y, high.y), std::max(size.z, high.z)};
        }
    }
    const world::Cell margin = {8, 0, 8};
    builder.fill_with_rock({
        .low = world::Cell(0, -kRockBelow, 0) - margin,
        .size = size + margin + margin + world::Cell(0, kRockBelow + kRockAbove, 0),
    });
    builder.get_level().start = builder.get_level().circuit.front();
    return {.name = interior.room_names.front(), .level = std::move(builder.get_level())};
}

} // namespace

template <typename Work> auto Generator::use_designer(const Work& work) const {
    std::unique_ptr<Designer> designer;
    {
        const std::scoped_lock lock(mutex_);
        if (!idle_.empty()) {
            designer = std::move(idle_.back());
            idle_.pop_back();
        }
    }
    if (!designer) {
        designer = std::make_unique<Designer>(scripts_);
    }
    auto result = work(*designer);
    const std::scoped_lock lock(mutex_);
    idle_.push_back(std::move(designer));
    return result;
}

Generator::Generator(script::SharedScripts scripts)
    : scripts_(std::move(scripts)),
      kinds_(use_designer([](const Designer& designer) { return designer.read_kinds(); })) {}

Generator::~Generator() = default;

const Kind* Generator::find_kind(std::string_view name) const {
    const auto found = std::ranges::find(kinds_, name, &Kind::name);
    return found == kinds_.end() ? nullptr : &*found;
}

GeneratedDungeon Generator::generate_with(std::string_view kind, std::uint64_t seed,
                                          const world::Box& envelope, const Cutting* cutting,
                                          std::uint32_t first_attempt) const {
    if (find_kind(kind) == nullptr) {
        throw std::invalid_argument("there is no such kind of dungeon");
    }
    const std::int32_t east = envelope.size.x / kColumnCells;
    const std::int32_t south = envelope.size.z / kColumnCells;
    const std::int32_t floors = envelope.size.y / kFloorCells;
    if (east < 2 || south < 1 || floors < 5 || floors > kMaxEnvelopeFloors ||
        east > kMaxEnvelopeColumns || south > kMaxEnvelopeColumns) {
        throw std::invalid_argument("an envelope is too small or too big for a dungeon");
    }
    const Request request = {
        .kind = kind,
        .seed = seed,
        .size = envelope.size,
        .entrance = get_entrance_cell(envelope),
        .first_attempt = first_attempt,
    };
    const std::optional<Interior> interior = use_designer(
        [&request](const Designer& designer) { return designer.make_interior(request); });
    if (!interior || !interior->exit) {
        throw std::runtime_error("no attempt at a dungeon works out");
    }
    LevelBuilder builder(envelope.low);
    builder.add_interior(*interior);
    if (cutting != nullptr) {
        add_cutting_exterior(builder, envelope, *cutting, *interior->exit);
    } else {
        add_field(builder, envelope, *interior->exit);
    }
    const auto place = [&builder](const std::vector<std::array<world::Cell, 2>>& pairs) {
        std::vector<std::array<world::Position, 2>> placed;
        placed.reserve(pairs.size());
        for (const auto& [from, to] : pairs) {
            placed.push_back({builder.get_position(from), builder.get_position(to)});
        }
        return placed;
    };
    return {
        .level = std::move(builder.get_level()),
        .attempt = interior->attempt,
        .room_names = interior->room_names,
        .drops = place(interior->drops),
        .doors = place(interior->doors),
    };
}

GeneratedDungeon Generator::generate(std::string_view kind, std::uint64_t seed,
                                     const world::Box& envelope) const {
    return generate_with(kind, seed, envelope, nullptr, 0);
}

GeneratedDungeon Generator::generate(std::string_view kind, std::uint64_t seed,
                                     const world::Box& envelope, const Cutting& cutting,
                                     std::uint32_t first_attempt) const {
    check_cutting(envelope, cutting);
    return generate_with(kind, seed, envelope, &cutting, first_attempt);
}

std::vector<RoomSample> Generator::make_room_samples(world::Cell low) const {
    const std::vector<Interior> interiors =
        use_designer([](const Designer& designer) { return designer.make_samples(); });
    std::vector<RoomSample> samples;
    samples.reserve(interiors.size());
    for (const Interior& interior : interiors) {
        samples.push_back(make_sample(interior, low));
    }
    return samples;
}

} // namespace dungeon
