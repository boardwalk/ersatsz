#include "world/spaces.h"

#include <algorithm>
#include <cstdint>

namespace world {

namespace {

void add(std::vector<Box>& boxes, Cell low, Cell high) {
    const Cell size = high - low;
    if (size.x > 0 && size.y > 0 && size.z > 0) {
        boxes.push_back({.low = low, .size = size});
    }
}

} // namespace

bool inside(const Space& space, const Position& point, float margin) {
    if (space.everywhere) {
        return true;
    }
    return std::ranges::any_of(space.boxes, [&point, margin](const Box& box) {
        const Vec3 at = from_to(position_of(box.low), point);
        const Vec3 size = to_metres(box.size);
        return at.x >= -margin && at.x <= size.x + margin && at.y >= -margin &&
               at.y <= size.y + margin && at.z >= -margin && at.z <= size.z + margin;
    });
}

Box air_above(const Box& ground) {
    // Two thousand kilometres each way.
    constexpr std::int32_t kFar = 4'194'304;
    return {
        .low = {ground.low.x - kFar, ground.low.y + ground.size.y, ground.low.z - kFar},
        .size = {ground.size.x + (2 * kFar), kFar, ground.size.z + (2 * kFar)},
    };
}

void add_without(std::vector<Box>& boxes, const Box& box, const Box& hollow) {
    const Cell low = box.low;
    const Cell high = box.low + box.size;
    const Cell in_low(std::max(low.x, hollow.low.x), std::max(low.y, hollow.low.y),
                      std::max(low.z, hollow.low.z));
    const Cell in_high(std::min(high.x, hollow.low.x + hollow.size.x),
                       std::min(high.y, hollow.low.y + hollow.size.y),
                       std::min(high.z, hollow.low.z + hollow.size.z));
    if (in_low.x >= in_high.x || in_low.y >= in_high.y || in_low.z >= in_high.z) {
        boxes.push_back(box);
        return;
    }
    add(boxes, low, {high.x, in_low.y, high.z});                                 // below
    add(boxes, {low.x, in_high.y, low.z}, high);                                 // above
    add(boxes, {low.x, in_low.y, low.z}, {in_low.x, in_high.y, high.z});         // west
    add(boxes, {in_high.x, in_low.y, low.z}, {high.x, in_high.y, high.z});       // east
    add(boxes, {in_low.x, in_low.y, low.z}, {in_high.x, in_high.y, in_low.z});   // north
    add(boxes, {in_low.x, in_low.y, in_high.z}, {in_high.x, in_high.y, high.z}); // south
}

} // namespace world
