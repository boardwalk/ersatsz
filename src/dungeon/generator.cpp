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
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace dungeon {

namespace {

// All measurements are in cells.
constexpr std::int32_t kRockAbove = 4;
constexpr std::int32_t kRockBelow = 8;
// Far enough that the camera stays over the field.
constexpr std::int32_t kRockAround = 56;

// `at` is in cells from the origin, and may be between them.
world::Position get_point(world::Cell origin, const world::Vec3& at) {
    const world::Cell cell(static_cast<std::int32_t>(std::floor(at.x)),
                           static_cast<std::int32_t>(std::floor(at.y)),
                           static_cast<std::int32_t>(std::floor(at.z)));
    const world::Vec3 rest = {at.x - static_cast<float>(cell.x), at.y - static_cast<float>(cell.y),
                              at.z - static_cast<float>(cell.z)};
    const float cell_metres = 1.0F / static_cast<float>(world::kCellsPerMetre);
    return world::normalize(world::add_offset(make_position(origin + cell), rest * cell_metres));
}

world::Box move_box(const world::Box& box, world::Cell by) {
    return {.low = box.low + by, .size = box.size};
}

std::vector<world::Box> move_boxes(const std::vector<world::Box>& boxes, world::Cell by) {
    std::vector<world::Box> moved;
    moved.reserve(boxes.size());
    for (const world::Box& box : boxes) {
        moved.push_back(move_box(box, by));
    }
    return moved;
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
                        bool has_field = true, const std::vector<world::Box>& standing = {}) {
        finish_open_spaces();
        level_.sky.boxes.push_back(get_air_above(get_world_box(block)));
        std::vector<world::Box> solid;
        if (inner_block) {
            std::vector<world::Box> outside = {*inner_block};
            outside.insert(outside.end(), open_hollows_.begin(), open_hollows_.end());
            outside.insert(outside.end(), standing.begin(), standing.end());
            solid = remove_hollows({block}, outside);
            const std::vector<world::Box> inside = remove_hollows({*inner_block}, roofed_hollows_);
            solid.insert(solid.end(), inside.begin(), inside.end());
        } else {
            std::vector<world::Box> hollows = roofed_hollows_;
            hollows.insert(hollows.end(), open_hollows_.begin(), open_hollows_.end());
            hollows.insert(hollows.end(), standing.begin(), standing.end());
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

    // `from` is the lowest corner of the box that the rooms are in.
    void add_interior(const Interior& interior, world::Cell from) {
        for (const std::vector<world::Box>& air : interior.spaces) {
            add_roofed_space(move_boxes(air, from));
        }
        for (const Part& part : interior.parts) {
            add_part({
                .shape = part.shape,
                .box = move_box(part.box, from),
                .high_side = part.high_side,
            });
        }
        for (const PlacedObject& object : interior.objects) {
            add_object(object, from);
        }
        for (const world::Cell cell : interior.circuit) {
            level_.circuit.push_back(get_position(from + cell));
        }
    }

    void add_object(const PlacedObject& object, world::Cell from) {
        level_.objects.push_back({
            .kind = object.kind,
            .position = get_point(base_ + from, object.at),
            .values = object.values,
            .orientation = object.orientation,
        });
    }

    // Without a place on the other side, it leads to its own.
    world::Position add_exit_portal(const Exit& exit, world::Cell from) {
        const world::Vec3 to_middle =
            world::rotate(exit.orientation, {0.0F, world::kPortalHeight * 0.5F, 0.0F});
        const world::Position foot =
            world::add_offset(get_point(base_ + from, exit.middle), to_middle * -1.0F);
        const world::Portal portal{
            .position = foot,
            .orientation = exit.orientation,
            .to = exit.to ? get_point(base_ + from, *exit.to) : foot,
            .turn = exit.to ? exit.to_orientation * world::invert(exit.orientation)
                            : world::Orientation(),
        };
        level_.objects.push_back(world::make_portal_object(portal));
        return portal.to;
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

// The ground under each box, in cells of the world.
std::vector<world::Area> make_areas(const std::vector<world::Box>& boxes, world::Cell by) {
    std::vector<world::Area> areas;
    areas.reserve(boxes.size());
    for (const world::Box& box : boxes) {
        areas.push_back(world::get_area(move_box(box, by)));
    }
    return areas;
}

// A level field at the height of the origin, with rock down to below the rooms.
void add_field(LevelBuilder& builder, const Request& request, const OutsideParts& outside) {
    const world::Cell low = {-kRockAround, outside.inside.low.y - kRockBelow, -kRockAround};
    const world::Cell high = {request.size.x + kRockAround, 0, request.size.z + kRockAround};
    std::vector<world::Box> standing;
    standing.reserve(outside.parts.size());
    for (const Part& part : outside.parts) {
        standing.push_back(part.box);
    }
    const bool has_rooms = outside.inside.size != world::Cell();
    builder.fill_with_rock({.low = low, .size = high - low},
                           has_rooms ? std::optional(outside.inside) : std::nullopt, true,
                           standing);
}

GeneratedDungeon build(const Request& request, const Design& design, bool has_field) {
    const OutsideParts& outside = design.outside;
    const world::Cell inner = outside.inside.low;
    LevelBuilder builder(request.origin);
    const world::Position entrance = get_point(request.origin, outside.entrance);
    for (const world::Box& hole : outside.holes) {
        builder.add_open_space(hole);
    }
    if (design.interior) {
        builder.add_interior(*design.interior, inner);
    }
    for (const Part& part : outside.parts) {
        builder.add_part(part);
    }
    if (design.interior && design.interior->exit) {
        const world::Position leads_to = builder.add_exit_portal(*design.interior->exit, inner);
        builder.add_walk_outside({entrance}, leads_to);
    }
    for (const PlacedObject& object : outside.objects) {
        builder.add_object(object, {});
    }
    if (has_field) {
        add_field(builder, request, outside);
    } else if (design.interior) {
        // A room may be at the bottom of the box, and the land has nothing under its surface.
        const world::Cell below(0, kRockBelow, 0);
        builder.fill_with_rock({.low = inner - below, .size = outside.inside.size + below},
                               outside.inside, false);
    } else {
        builder.finish_without_rock();
    }
    builder.get_level().start = entrance;
    const auto place = [&](const std::vector<std::array<world::Cell, 2>>& pairs) {
        std::vector<std::array<world::Position, 2>> placed;
        placed.reserve(pairs.size());
        for (const auto& [from, to] : pairs) {
            placed.push_back(
                {builder.get_position(inner + from), builder.get_position(inner + to)});
        }
        return placed;
    };
    const Interior none;
    const Interior& interior = design.interior ? *design.interior : none;
    return {
        .level = std::move(builder.get_level()),
        .outside =
            {
                .inside = move_box(outside.inside, request.origin),
                .holes = make_areas(outside.holes, request.origin),
                .blocked = make_areas(outside.blocked, request.origin),
                .entrance = entrance,
                .values = outside.values,
            },
        .room_names = interior.room_names,
        .drops = place(interior.drops),
        .doors = place(interior.doors),
    };
}

// All heights are those of the origin.
class LevelGround : public Ground {
public:
    [[nodiscard]] double get_height(std::int32_t /*east*/, std::int32_t /*south*/) const override {
        return 0.0;
    }
    [[nodiscard]] std::array<double, 2> measure(world::Cell /*low*/,
                                                world::Cell /*high*/) const override {
        return {0.0, 0.0};
    }
    [[nodiscard]] bool has_wall(world::Cell /*low*/, world::Cell /*high*/) const override {
        return false;
    }
    [[nodiscard]] std::int32_t get_block_size() const override {
        return 8;
    }
};

RoomSample make_sample(const Interior& interior, world::Cell low) {
    LevelBuilder builder(low);
    builder.add_interior(interior, {});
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
    : scripts_(std::make_shared<const script::CompiledScripts>(std::move(scripts))),
      kinds_(use_designer([](const Designer& designer) { return designer.read_kinds(); })) {}

Generator::~Generator() = default;

const Kind* Generator::find_kind_with(std::string_view plan) const {
    const auto found = std::ranges::find_if(kinds_, [plan](const Kind& kind) {
        return std::ranges::find(kind.plans, plan) != kind.plans.end();
    });
    return found == kinds_.end() ? nullptr : &*found;
}

bool Generator::has_plan(std::string_view kind, std::string_view plan) const {
    const auto found = std::ranges::find(kinds_, kind, &Kind::name);
    return found != kinds_.end() && std::ranges::find(found->plans, plan) != found->plans.end();
}

std::optional<Claim> Generator::get_claim(std::string_view kind, std::string_view plan) const {
    if (!has_plan(kind, plan)) {
        return std::nullopt;
    }
    return use_designer([&](const Designer& designer) { return designer.read_claim(kind, plan); });
}

std::optional<GeneratedDungeon> Generator::make(const Request& request, const Ground& ground,
                                                bool whole) const {
    if (!has_plan(request.kind, request.plan)) {
        return std::nullopt;
    }
    const std::optional<Design> design = use_designer(
        [&](const Designer& designer) { return designer.make_design(request, ground, whole); });
    if (!design) {
        return std::nullopt;
    }
    if (whole && design->has_rooms && !design->interior) {
        throw std::runtime_error("no attempt at the rooms works out");
    }
    return build(request, *design, false);
}

GeneratedDungeon Generator::make_alone(std::string_view kind, std::string_view plan,
                                       std::uint64_t seed, world::Cell low) const {
    const std::optional<Claim> claim = get_claim(kind, plan);
    if (!claim) {
        throw std::invalid_argument("there is no such kind or plan");
    }
    const Request request = {
        .kind = kind,
        .plan = plan,
        .seed = seed,
        .origin = low,
        .size = claim->size,
    };
    const LevelGround ground;
    const std::optional<Design> design = use_designer(
        [&](const Designer& designer) { return designer.make_design(request, ground, true); });
    if (!design || (design->has_rooms && !design->interior)) {
        throw std::runtime_error("no attempt at the rooms works out");
    }
    return build(request, *design, true);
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
