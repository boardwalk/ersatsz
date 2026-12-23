#include "world/spaces.h"

#include <algorithm>
#include <cstdint>

namespace world {

namespace {

void add_box(std::vector<Box>& boxes, Cell low, Cell high) {
    const Cell size = high - low;
    if (size.x > 0 && size.y > 0 && size.z > 0) {
        boxes.push_back({.low = low, .size = size});
    }
}

} // namespace

bool is_inside(const Space& space, const Position& point, float margin) {
    if (space.is_everywhere) {
        return true;
    }
    return std::ranges::any_of(space.boxes, [&point, margin](const Box& box) {
        const Vec3 offset = get_offset(make_position(box.low), point);
        const Vec3 size = convert_to_metres(box.size);
        return offset.x >= -margin && offset.x <= size.x + margin && offset.y >= -margin &&
               offset.y <= size.y + margin && offset.z >= -margin && offset.z <= size.z + margin;
    });
}

Box get_air_above(const Box& ground) {
    // About 2,000 km.
    constexpr std::int32_t kFar = 4'194'304;
    return {
        .low = {ground.low.x - kFar, ground.low.y + ground.size.y, ground.low.z - kFar},
        .size = {ground.size.x + (2 * kFar), kFar, ground.size.z + (2 * kFar)},
    };
}

void add_parts_outside(std::vector<Box>& boxes, const Box& box, const Box& hollow) {
    const Cell low = box.low;
    const Cell high = box.low + box.size;
    const Cell hole_low(std::max(low.x, hollow.low.x), std::max(low.y, hollow.low.y),
                        std::max(low.z, hollow.low.z));
    const Cell hole_high(std::min(high.x, hollow.low.x + hollow.size.x),
                         std::min(high.y, hollow.low.y + hollow.size.y),
                         std::min(high.z, hollow.low.z + hollow.size.z));
    if (hole_low.x >= hole_high.x || hole_low.y >= hole_high.y || hole_low.z >= hole_high.z) {
        boxes.push_back(box);
        return;
    }
    add_box(boxes, low, {high.x, hole_low.y, high.z});                               // below
    add_box(boxes, {low.x, hole_high.y, low.z}, high);                               // above
    add_box(boxes, {low.x, hole_low.y, low.z}, {hole_low.x, hole_high.y, high.z});   // west
    add_box(boxes, {hole_high.x, hole_low.y, low.z}, {high.x, hole_high.y, high.z}); // east
    add_box(boxes, {hole_low.x, hole_low.y, low.z},
            {hole_high.x, hole_high.y, hole_low.z}); // north
    add_box(boxes, {hole_low.x, hole_low.y, hole_high.z},
            {hole_high.x, hole_high.y, high.z}); // south
}

} // namespace world
