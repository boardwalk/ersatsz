#include "text/field.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace text {

namespace {

// The square of the distance from a point to a piece of an outline.
float squared_distance(const Segment& s, float x, float y) {
    const float ex = s.bx - s.ax;
    const float ey = s.by - s.ay;
    const float length = (ex * ex) + (ey * ey);
    const float t = length > 0.0F
                        ? std::clamp((((x - s.ax) * ex) + ((y - s.ay) * ey)) / length, 0.0F, 1.0F)
                        : 0.0F;
    const float dx = s.ax + (t * ex) - x;
    const float dy = s.ay + (t * ey) - y;
    return (dx * dx) + (dy * dy);
}

// The square of the distance from a point to the nearest of the pieces near
// its row, if it is within `reach`, and otherwise reach squared.
float nearest_squared(const std::vector<const Segment*>& near, float x, float y, float reach) {
    float nearest = reach * reach;
    for (const Segment* s : near) {
        if (std::min(s->ax, s->bx) <= x + reach && std::max(s->ax, s->bx) >= x - reach) {
            nearest = std::min(nearest, squared_distance(*s, x, y));
        }
    }
    return nearest;
}

// The pieces of an outline within `reach` of a row, and where the outline
// crosses it, in order along it, and which way.
void gather_row(const std::vector<Segment>& segments, float y, float reach,
                std::vector<const Segment*>& near, std::vector<std::pair<float, int>>& crossings) {
    near.clear();
    crossings.clear();
    for (const Segment& s : segments) {
        if (std::min(s.ay, s.by) <= y + reach && std::max(s.ay, s.by) >= y - reach) {
            near.push_back(&s);
        }
        if ((s.ay <= y) != (s.by <= y)) {
            const float x = s.ax + ((y - s.ay) / (s.by - s.ay) * (s.bx - s.ax));
            crossings.emplace_back(x, s.by > s.ay ? 1 : -1);
        }
    }
    std::ranges::sort(crossings);
}

} // namespace

std::optional<Field> make_field(const Face& face, std::uint32_t glyph, Detail detail) {
    const std::optional<Outline> outline = face.outline(glyph, texels_per_em(detail));
    if (!outline) {
        return std::nullopt;
    }
    Field field;
    field.left = outline->left - kRange;
    field.top = outline->top - kRange;
    field.width = outline->right - outline->left + (2 * kRange);
    field.height = outline->bottom - outline->top + (2 * kRange);
    field.texels.assign(
        static_cast<std::size_t>(field.width) * static_cast<std::size_t>(field.height), 0);

    // A row at a time: the pieces of the outline near enough to matter to
    // its distances, and where the outline crosses the row, and which way,
    // from which the winding at any texel along it is counted.
    const float reach = static_cast<float>(kRange) + 1.0F;
    std::vector<const Segment*> near;
    std::vector<std::pair<float, int>> crossings;
    for (int j = 0; j < field.height; ++j) {
        const float y = static_cast<float>(field.top + j) + 0.5F;
        gather_row(outline->segments, y, reach, near, crossings);
        // The winding at a texel is the sum of the crossings to its right:
        // all of them, less each one the walk along the row has passed.
        int winding = 0;
        for (const auto& crossing : crossings) {
            winding += crossing.second;
        }
        std::size_t next = 0;
        for (int i = 0; i < field.width; ++i) {
            const float x = static_cast<float>(field.left + i) + 0.5F;
            while (next < crossings.size() && crossings[next].first <= x) {
                winding -= crossings[next].second;
                ++next;
            }
            const float distance =
                std::sqrt(nearest_squared(near, x, y, reach)) * (winding != 0 ? 1.0F : -1.0F);
            const float value = static_cast<float>(kOnEdge) + (distance * kStepsPerTexel);
            field.texels[(static_cast<std::size_t>(j) * static_cast<std::size_t>(field.width)) +
                         static_cast<std::size_t>(i)] =
                static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 255.0F)));
        }
    }
    return field;
}

} // namespace text
