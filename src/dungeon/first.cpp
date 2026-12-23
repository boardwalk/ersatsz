#include "dungeon/first.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <utility>

namespace dungeon {

namespace {

// All measurements here are in metres, and must be multiples of a half.
constexpr float kBottom = -10.0F;
constexpr float kField = 10.0F;

// East, up and south of the dungeon's base.
struct Point {
    float x;
    float y;
    float z;

    constexpr Point(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
};

struct Span {
    Point low;
    Point high;

    constexpr Span(Point low_, Point high_) : low(low_), high(high_) {}
};

class Builder {
public:
    explicit Builder(world::Cell base) : base_(base) {}

    void add_box(Span span, world::Surface surface = world::Surface::Stone) {
        add_piece(world::Shape::Box, world::Side::East, span, surface);
    }

    void add_ramp(Span span, world::Side high_side) {
        add_piece(world::Shape::Ramp, high_side, span, world::Surface::Stone);
    }

    void add_space(std::initializer_list<Span> hollows) {
        world::Space space;
        for (const Span& hollow : hollows) {
            space.boxes.push_back(make_box(hollow));
            hollows_.push_back(make_box(hollow));
        }
        level_.spaces.push_back(std::move(space));
    }

    void add_open_space(Span hollow) {
        open_spaces_.push_back({.boxes = {make_box(hollow)}});
        level_.sky.boxes.push_back(make_box(hollow));
        hollows_.push_back(make_box(hollow));
    }

    // Fills everything except the hollows, so call it after all of them are
    // added.
    void fill_with_rock(Span span) {
        level_.spaces.insert(level_.spaces.end(), open_spaces_.begin(), open_spaces_.end());
        level_.open_space_count = open_spaces_.size();
        level_.sky.boxes.push_back(get_air_above(make_box(span)));
        std::vector<world::Box> solid = {make_box(span)};
        for (const world::Box& hollow : hollows_) {
            std::vector<world::Box> remaining;
            for (const world::Box& part : solid) {
                add_parts_outside(remaining, part, hollow);
            }
            solid = std::move(remaining);
        }
        const std::int32_t top_height = base_.y + convert_to_cells(span.high).y;
        for (const world::Box& part : solid) {
            level_.pieces.push_back(make_grid_piece(world::Shape::Box, part,
                                                    part.low.y + part.size.y == top_height
                                                        ? world::Surface::Grass
                                                        : world::Surface::Stone));
        }
    }

    [[nodiscard]] world::Position get_position(Point point) const {
        return add_offset(make_position(base_), {point.x, point.y, point.z});
    }

    void add_to_circuit(Point point) {
        level_.circuit.push_back(get_position(point));
    }

    world::Level& get_level() {
        return level_;
    }

private:
    static world::Cell convert_to_cells(Point point) {
        const auto count = [](float metres) {
            return static_cast<std::int32_t>(std::lround(metres * world::kCellsPerMetre));
        };
        return {count(point.x), count(point.y), count(point.z)};
    }

    [[nodiscard]] world::Box make_box(Span span) const {
        return {
            .low = base_ + convert_to_cells(span.low),
            .size = convert_to_cells(span.high) - convert_to_cells(span.low),
        };
    }

    void add_piece(world::Shape shape, world::Side high_side, Span span, world::Surface surface) {
        level_.pieces.push_back(make_grid_piece(shape, make_box(span), surface, high_side));
    }

    world::Cell base_;
    world::Level level_;
    std::vector<world::Box> hollows_;
    std::vector<world::Space> open_spaces_;
};

// Leaves about 4 m above the highest place to stand, which is enough for a
// full jump. Only the tunnel is lower.
void add_hollows(Builder& builder) {
    // The entrance: a trench.
    builder.add_open_space({{-12.0F, 4.0F, 8.0F}, {0.0F, kField, 12.0F}});
    // The start room.
    builder.add_space({{{0.0F, 4.0F, 4.0F}, {10.0F, 9.0F, 16.0F}}});
    // A corridor, then a ramp down.
    builder.add_space({
        {{10.0F, 4.0F, 8.0F}, {16.0F, 8.5F, 12.0F}},
        {{16.0F, 2.0F, 8.0F}, {20.0F, 8.5F, 12.0F}},
    });
    // The pit room.
    builder.add_space({
        {{20.0F, 2.0F, 2.0F}, {23.0F, 8.0F, 18.0F}},
        {{23.0F, -2.0F, 2.0F}, {33.0F, 8.0F, 18.0F}},
        {{33.0F, 2.0F, 2.0F}, {40.0F, 8.0F, 18.0F}},
    });
    // A shaft from the field into the pit room.
    builder.add_open_space({{21.0F, 8.0F, 5.0F}, {23.0F, kField, 7.0F}});
    // Three ways to the lower room: big steps, a long ramp, and a tunnel.
    builder.add_space({
        {{40.0F, 0.0F, 4.0F}, {44.0F, 6.5F, 8.0F}},
        {{44.0F, -2.0F, 4.0F}, {48.0F, 4.5F, 8.0F}},
        {{48.0F, -4.0F, 4.0F}, {52.0F, 2.5F, 8.0F}},
    });
    builder.add_space({
        {{40.0F, -4.0F, 10.0F}, {44.0F, 6.5F, 14.0F}},
        {{44.0F, -4.0F, 10.0F}, {48.0F, 4.5F, 14.0F}},
        {{48.0F, -4.0F, 10.0F}, {52.0F, 2.5F, 14.0F}},
    });
    builder.add_space({
        {{33.0F, -2.0F, 15.0F}, {44.0F, 1.0F, 18.0F}},
        {{44.0F, -4.0F, 15.0F}, {48.0F, 1.0F, 18.0F}},
        {{48.0F, -4.0F, 15.0F}, {52.0F, -1.0F, 18.0F}},
    });
    // The lower room.
    builder.add_space({{{52.0F, -4.0F, 0.0F}, {66.0F, 3.5F, 20.0F}}});
}

void add_pieces(Builder& builder) {
    // The ramp in the trench.
    builder.add_ramp({{-12.0F, 4.0F, 8.0F}, {0.0F, kField, 12.0F}}, world::Side::West);
    // A hurdle in the corridor, and the ramp at its end.
    builder.add_box({{13.0F, 4.0F, 8.0F}, {13.5F, 5.0F, 12.0F}});
    builder.add_ramp({{16.0F, 2.0F, 8.0F}, {20.0F, 4.0F, 12.0F}}, world::Side::West);

    // Two stepping stones, and two ramps to climb out of the pit.
    builder.add_box({{25.0F, -2.0F, 9.0F}, {27.0F, 2.0F, 11.0F}});
    builder.add_box({{29.0F, -2.0F, 8.0F}, {31.0F, 3.0F, 10.0F}});
    builder.add_ramp({{23.0F, -2.0F, 16.0F}, {31.0F, 2.0F, 18.0F}}, world::Side::West);
    builder.add_ramp({{25.0F, -2.0F, 2.0F}, {33.0F, 2.0F, 4.0F}}, world::Side::East);
    // Two posts that are too close together to walk between.
    builder.add_box({{36.0F, 2.0F, 13.5F}, {37.0F, 4.0F, 14.5F}});
    builder.add_box({{36.0F, 2.0F, 15.0F}, {37.0F, 4.0F, 16.0F}});

    // A kerb around the shaft, so that nobody falls in by walking.
    builder.add_box({{20.5F, kField, 4.5F}, {23.5F, kField + 1.0F, 5.0F}});
    builder.add_box({{20.5F, kField, 7.0F}, {23.5F, kField + 1.0F, 7.5F}});
    builder.add_box({{20.5F, kField, 5.0F}, {21.0F, kField + 1.0F, 7.0F}});
    builder.add_box({{23.0F, kField, 5.0F}, {23.5F, kField + 1.0F, 7.0F}});

    // The ramps in the long passage and in the tunnel.
    builder.add_ramp({{40.0F, -4.0F, 10.0F}, {52.0F, 2.0F, 14.0F}}, world::Side::West);
    builder.add_ramp({{44.0F, -4.0F, 15.0F}, {48.0F, -2.0F, 18.0F}}, world::Side::West);

    // Three pillars in the lower room, the last one with gold on top.
    builder.add_box({{55.0F, -4.0F, 9.0F}, {57.0F, -3.0F, 11.0F}});
    builder.add_box({{58.0F, -4.0F, 6.0F}, {60.0F, -2.0F, 8.0F}});
    builder.add_box({{61.0F, -4.0F, 9.0F}, {63.0F, -1.5F, 11.0F}});
    builder.add_box({{61.0F, -1.5F, 9.0F}, {63.0F, -1.0F, 11.0F}}, world::Surface::Gold);
}

void add_circuit(Builder& builder) {
    builder.add_to_circuit({-13.5F, kField, 10.0F});
    builder.add_to_circuit({1.5F, 4.0F, 10.0F});
    builder.add_to_circuit({11.0F, 4.0F, 10.0F});
    builder.add_to_circuit({15.0F, 4.0F, 10.0F});
    builder.add_to_circuit({21.5F, 2.0F, 10.0F});
    builder.add_to_circuit({26.0F, 2.0F, 10.0F});
    builder.add_to_circuit({30.0F, 3.0F, 9.0F});
    builder.add_to_circuit({34.5F, 2.0F, 9.0F});
    builder.add_to_circuit({38.5F, 2.0F, 12.0F});
    builder.add_to_circuit({53.5F, -4.0F, 12.0F});
    builder.add_to_circuit({56.0F, -3.0F, 10.0F});
    builder.add_to_circuit({59.0F, -2.0F, 7.0F});
    builder.add_to_circuit({62.0F, -1.0F, 10.0F});
    builder.get_level().positions_to_gold = builder.get_level().circuit.size();

    // Back through the tunnel and the pit.
    builder.add_to_circuit({62.0F, -4.0F, 14.0F});
    builder.add_to_circuit({54.0F, -4.0F, 16.5F});
    builder.add_to_circuit({34.5F, -2.0F, 16.5F});
    builder.add_to_circuit({32.0F, -2.0F, 17.0F});
    builder.add_to_circuit({22.0F, 2.0F, 17.0F});
    builder.add_to_circuit({21.5F, 2.0F, 10.0F});
    builder.add_to_circuit({15.0F, 4.0F, 10.0F});
    builder.add_to_circuit({11.0F, 4.0F, 10.0F});
    builder.add_to_circuit({1.5F, 4.0F, 10.0F});
    builder.add_to_circuit({-13.5F, kField, 10.0F});
    builder.add_to_circuit({-18.0F, kField, 10.0F});
}

} // namespace

world::Level make_first_dungeon(world::Cell base) {
    Builder builder(base);
    add_hollows(builder);
    builder.fill_with_rock({{-48.0F, kBottom, -28.0F}, {96.0F, kField, 48.0F}});
    add_pieces(builder);
    builder.get_level().start = builder.get_position({-18.0F, kField, 10.0F});
    add_circuit(builder);
    return std::move(builder.get_level());
}

} // namespace dungeon
