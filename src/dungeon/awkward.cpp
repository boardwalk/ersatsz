#include "dungeon/awkward.h"

#include "world/spaces.h"

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <utility>

namespace dungeon {

namespace {

// A box from one corner to the opposite one, in metres from the base: east,
// up, south. Halves of a metre are the finest the grid allows.
struct Span {
    world::Vec3 low;
    world::Vec3 high;

    constexpr Span(world::Vec3 low_, world::Vec3 high_) : low(low_), high(high_) {}
};

class Carver {
public:
    explicit Carver(world::Cell base) : base_(base) {}

    // A space made of these boxes of air.
    void room(std::initializer_list<Span> hollows) {
        world::Space space;
        for (const Span& hollow : hollows) {
            space.boxes.push_back(box_of(hollow));
            hollows_.push_back(box_of(hollow));
        }
        dungeon_.spaces.push_back(std::move(space));
    }

    // Air that belongs to no space.
    void hollow(Span span) {
        open_.push_back(box_of(span));
        hollows_.push_back(box_of(span));
    }

    // Something standing in the air.
    void box(Span span) {
        const world::Box box = box_of(span);
        things_.push_back(on_grid(world::Shape::Box, box));
    }
    void ramp(Span span, world::Side highest) {
        const world::Box box = box_of(span);
        things_.push_back(on_grid(world::Shape::Ramp, box, world::Surface::Stone, highest));
    }

    // Fills a box with rock wherever no air is, and puts in the things. Over
    // the rock is the open air, and a hollow that comes up through the top
    // of the rock is part of it and a place of its own. Every room has to be
    // there already.
    world::Level finish(Span rock) {
        const world::Box ground = box_of(rock);
        dungeon_.sky.boxes.push_back(air_above(ground));
        for (const world::Box& hollow : open_) {
            if (hollow.low.y + hollow.size.y == ground.low.y + ground.size.y) {
                dungeon_.sky.boxes.push_back(hollow);
                dungeon_.spaces.push_back({.boxes = {hollow}});
                dungeon_.open_spaces += 1;
            }
        }
        std::vector<world::Box> solid = {ground};
        for (const world::Box& hollow : hollows_) {
            std::vector<world::Box> left;
            for (const world::Box& part : solid) {
                add_without(left, part, hollow);
            }
            solid = std::move(left);
        }
        for (const world::Box& part : solid) {
            dungeon_.pieces.push_back(on_grid(world::Shape::Box, part));
        }
        dungeon_.pieces.insert(dungeon_.pieces.end(), things_.begin(), things_.end());
        dungeon_.start = position_of(base_);
        return std::move(dungeon_);
    }

private:
    [[nodiscard]] world::Cell cell_of(world::Vec3 metres) const {
        const auto cells = [](float value) {
            return static_cast<std::int32_t>(
                std::lround(value * static_cast<float>(world::kCellsPerMetre)));
        };
        return base_ + world::Cell(cells(metres.x), cells(metres.y), cells(metres.z));
    }
    [[nodiscard]] world::Box box_of(Span span) const {
        const world::Cell low = cell_of(span.low);
        return {.low = low, .size = cell_of(span.high) - low};
    }

    world::Cell base_;
    world::Level dungeon_;
    std::vector<world::Box> hollows_;
    // The hollows that belong to no space.
    std::vector<world::Box> open_;
    std::vector<world::Piece> things_;
};

// Rooms on top of one another, joined through floors and ceilings.
world::Level stacked(world::Cell base) {
    Carver carve(base);
    carve.room({{{0.0F, 0.0F, 0.0F}, {12.0F, 4.0F, 12.0F}}});
    // Right above it, with a hole in its floor down into it.
    carve.room(
        {{{2.0F, 6.0F, 2.0F}, {10.0F, 10.0F, 10.0F}}, {{5.0F, 4.0F, 5.0F}, {7.0F, 6.0F, 7.0F}}});
    carve.room({{{12.0F, 0.0F, 4.0F}, {18.0F, 3.0F, 8.0F}}});
    // Above and to one side of the second, with a hole down into its ceiling.
    carve.room(
        {{{6.0F, 11.0F, 0.0F}, {14.0F, 14.0F, 6.0F}}, {{7.0F, 10.0F, 3.0F}, {8.0F, 11.0F, 4.0F}}});
    carve.box({{3.0F, 0.0F, 3.0F}, {4.0F, 3.0F, 4.0F}});
    // A slab that stands on nothing.
    carve.box({{8.0F, 2.0F, 8.0F}, {10.0F, 2.5F, 10.0F}});
    carve.ramp({{2.0F, 6.0F, 7.0F}, {6.0F, 8.0F, 10.0F}}, world::Side::West);
    return carve.finish({{-6.0F, -6.0F, -6.0F}, {26.0F, 22.0F, 26.0F}});
}

// A room shaped like a C that wraps round another, with three doorways
// between them: a line of sight can leave the outer room and come back in.
world::Level wrapped(world::Cell base) {
    Carver carve(base);
    carve.room({
        {{0.0F, 0.0F, 0.0F}, {4.0F, 5.0F, 14.0F}},
        {{4.0F, 0.0F, 0.0F}, {14.0F, 5.0F, 4.0F}},
        {{4.0F, 0.0F, 10.0F}, {14.0F, 5.0F, 14.0F}},
    });
    carve.room({
        {{6.0F, 0.0F, 6.0F}, {12.0F, 3.0F, 8.0F}},
        {{4.0F, 0.0F, 6.5F}, {6.0F, 2.5F, 7.5F}},
        {{9.0F, 0.0F, 4.0F}, {10.0F, 2.5F, 6.0F}},
        {{9.0F, 0.0F, 8.0F}, {10.0F, 2.5F, 10.0F}},
    });
    carve.room({{{14.0F, 0.0F, 1.0F}, {20.0F, 4.0F, 3.0F}}});
    // Taller than the room it opens off.
    carve.room({{{14.0F, 0.0F, 11.0F}, {20.0F, 7.0F, 13.0F}}});
    carve.box({{1.0F, 0.0F, 6.0F}, {2.0F, 4.0F, 8.0F}});
    return carve.finish({{-6.0F, -6.0F, -6.0F}, {26.0F, 12.0F, 20.0F}});
}

// A room shaped like an L whose ceiling steps down, with rooms off both ends
// and one tucked into its corner, a hole up to the sky, and things standing
// in and against its doorways.
world::Level ell(world::Cell base) {
    Carver carve(base);
    carve.room(
        {{{0.0F, 0.0F, 0.0F}, {14.0F, 4.0F, 4.0F}}, {{10.0F, 0.0F, 4.0F}, {14.0F, 3.0F, 14.0F}}});
    carve.room({{{-6.0F, 0.0F, 0.0F}, {0.0F, 4.0F, 4.0F}}});
    carve.room({{{10.0F, 0.0F, 14.0F}, {14.0F, 3.0F, 20.0F}}});
    // Beyond that one, in a line with its doorway, and far taller.
    carve.room({{{9.0F, 0.0F, 20.0F}, {15.0F, 7.0F, 26.0F}}});
    // In the corner of the L, with a doorway into each arm of it.
    carve.room({
        {{2.0F, 0.0F, 6.0F}, {8.0F, 3.0F, 12.0F}},
        {{4.0F, 0.0F, 4.0F}, {6.0F, 2.5F, 6.0F}},
        {{8.0F, 0.0F, 8.0F}, {10.0F, 2.0F, 9.0F}},
    });
    carve.hollow({{1.0F, 4.0F, 1.0F}, {3.0F, 12.0F, 3.0F}});
    // Flat against a wall, and flat against a doorway from inside.
    carve.box({{13.0F, 0.0F, 2.0F}, {14.0F, 4.0F, 3.0F}});
    carve.box({{0.0F, 0.0F, 1.0F}, {1.0F, 2.0F, 2.0F}});
    // Right in a doorway, half in each room.
    carve.box({{11.0F, 0.0F, 13.5F}, {12.0F, 1.5F, 14.0F}});
    carve.box({{11.0F, 0.0F, 14.0F}, {12.0F, 1.5F, 14.5F}});
    return carve.finish({{-10.0F, -6.0F, -6.0F}, {20.0F, 12.0F, 30.0F}});
}

// A tall shaft with rooms off it at different heights on different sides,
// and one beneath it.
world::Level tower(world::Cell base) {
    Carver carve(base);
    carve.room({{{0.0F, 0.0F, 0.0F}, {4.0F, 16.0F, 4.0F}}});
    carve.room({{{4.0F, 2.0F, 0.0F}, {10.0F, 5.0F, 4.0F}}});
    carve.room({{{-6.0F, 8.0F, 0.0F}, {0.0F, 11.0F, 4.0F}}});
    carve.room({{{0.0F, 5.0F, 4.0F}, {4.0F, 8.0F, 10.0F}}});
    carve.room({{{0.0F, 12.0F, -6.0F}, {4.0F, 15.0F, 0.0F}}});
    carve.room(
        {{{0.0F, -4.0F, 0.0F}, {4.0F, -1.0F, 4.0F}}, {{1.0F, -1.0F, 1.0F}, {3.0F, 0.0F, 3.0F}}});
    carve.ramp({{0.0F, 0.0F, 0.0F}, {4.0F, 2.0F, 1.0F}}, world::Side::East);
    return carve.finish({{-10.0F, -8.0F, -10.0F}, {14.0F, 20.0F, 14.0F}});
}

// Ramps lying against things: against the whole of a wall, against a low
// wall that covers only part of a ramp's side, against one another, and half
// way out of an alcove.
world::Level ramps(world::Cell base) {
    Carver carve(base);
    carve.room(
        {{{0.0F, 0.0F, 0.0F}, {16.0F, 6.0F, 10.0F}}, {{16.0F, 0.0F, 2.0F}, {20.0F, 3.0F, 5.0F}}});
    carve.room({{{4.0F, 0.0F, 10.0F}, {8.0F, 4.0F, 16.0F}}});
    // A low wall, and a ramp longer and higher than it against its side.
    carve.box({{4.0F, 0.0F, 3.0F}, {10.0F, 2.0F, 4.0F}});
    carve.ramp({{2.0F, 0.0F, 4.0F}, {12.0F, 4.0F, 6.0F}}, world::Side::East);
    // A ramp of the same shape right beside that one.
    carve.ramp({{2.0F, 0.0F, 6.0F}, {12.0F, 4.0F, 7.0F}}, world::Side::East);
    // Flat against the room's wall, beside a doorway.
    carve.ramp({{8.0F, 0.0F, 8.0F}, {14.0F, 3.0F, 10.0F}}, world::Side::West);
    // Against the wall the other way, with a block against its side.
    carve.ramp({{0.0F, 0.0F, 0.0F}, {1.0F, 2.5F, 6.0F}}, world::Side::North);
    carve.box({{1.0F, 0.0F, 4.0F}, {2.0F, 1.5F, 6.0F}});
    // Half in the alcove and half out of it.
    carve.ramp({{14.0F, 0.0F, 2.0F}, {18.0F, 2.0F, 3.0F}}, world::Side::East);
    return carve.finish({{-6.0F, -6.0F, -6.0F}, {26.0F, 12.0F, 22.0F}});
}

// Pieces thrown together the way scenery is: sunk into the floor, pushed
// through walls and through one another, lying across doorways, buried in
// the rock, and ramps of different shapes side by side.
world::Level jumble(world::Cell base) {
    Carver carve(base);
    carve.room({{{0.0F, 0.0F, 0.0F}, {14.0F, 5.0F, 10.0F}}});
    carve.room({{{14.0F, 0.0F, 3.0F}, {22.0F, 4.0F, 7.0F}}});
    carve.room({{{2.0F, 0.0F, 10.0F}, {6.0F, 3.0F, 16.0F}}});
    // Half sunk into the floor, and through the floor and a wall at once.
    carve.box({{2.0F, -1.0F, 2.0F}, {4.0F, 1.0F, 4.0F}});
    carve.box({{-1.0F, -0.5F, 6.0F}, {1.5F, 2.0F, 8.0F}});
    // Through one another.
    carve.box({{6.0F, 0.0F, 1.0F}, {9.0F, 2.0F, 3.0F}});
    carve.box({{7.0F, 1.0F, 2.0F}, {8.0F, 3.5F, 5.0F}});
    carve.ramp({{5.0F, 0.0F, 2.0F}, {10.0F, 2.5F, 4.0F}}, world::Side::East);
    // Through the wall between two rooms, and across a doorway.
    carve.box({{12.0F, 0.0F, 8.0F}, {16.0F, 2.5F, 9.0F}});
    carve.box({{13.0F, 0.0F, 4.0F}, {15.0F, 1.0F, 5.0F}});
    carve.ramp({{3.0F, 0.0F, 8.0F}, {5.0F, 2.0F, 12.0F}}, world::Side::South);
    // Ramps of different shapes side by side, and one up through the ceiling.
    carve.ramp({{9.0F, 0.0F, 6.0F}, {13.0F, 2.0F, 7.0F}}, world::Side::East);
    carve.ramp({{8.0F, 0.0F, 7.0F}, {12.0F, 3.0F, 8.0F}}, world::Side::West);
    carve.ramp({{16.0F, 0.0F, 5.0F}, {21.0F, 6.0F, 7.0F}}, world::Side::East);
    // Deep in the rock, where nothing should ever show it.
    carve.box({{7.0F, -4.0F, 12.0F}, {9.0F, -2.0F, 14.0F}});
    return carve.finish({{-6.0F, -6.0F, -6.0F}, {28.0F, 10.0F, 22.0F}});
}

} // namespace

std::vector<Awkward> awkward_dungeons(world::Cell base) {
    std::vector<Awkward> all;
    all.push_back({.name = "stacked", .dungeon = stacked(base)});
    all.push_back({.name = "wrapped", .dungeon = wrapped(base)});
    all.push_back({.name = "ell", .dungeon = ell(base)});
    all.push_back({.name = "tower", .dungeon = tower(base)});
    all.push_back({.name = "ramps", .dungeon = ramps(base)});
    all.push_back({.name = "jumble", .dungeon = jumble(base)});
    return all;
}

} // namespace dungeon
