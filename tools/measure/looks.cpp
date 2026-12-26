#include "looks.h"

#include "solids.h"
#include "world/position.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <tuple>
#include <vector>

namespace measure {

namespace {

constexpr float kEyes = 3.0F; // cells
constexpr float kFarthest = 64.0F;
constexpr float kNearest = 1.0F;
// Rooms can be turned by quarters, and keep the same spots with this.
constexpr std::int32_t kEvery = 4; // cells
constexpr std::array<float, kViewPitches> kPitches = {-50.0F, -20.0F, 0.0F, 20.0F, 50.0F};

View gather_view(const Map& map, const Spot& spot) {
    constexpr float kDegree = std::numbers::pi_v<float> / 180.0F;
    const world::Vec3 eyes(static_cast<float>(spot.x), spot.height + kEyes,
                           static_cast<float>(spot.z));
    View view{};
    for (std::size_t row = 0; row < kViewPitches; ++row) {
        const float pitch = kPitches.at(row) * kDegree;
        for (std::size_t yaw = 0; yaw < kViewYaws; ++yaw) {
            // Halfway between the directions of the grid, so that none runs along a wall.
            const float angle =
                (static_cast<float>(yaw) + 0.5F) * 360.0F / static_cast<float>(kViewYaws) * kDegree;
            const world::Vec3 way(std::cos(angle) * std::cos(pitch), std::sin(pitch),
                                  std::sin(angle) * std::cos(pitch));
            view.at((row * kViewYaws) + yaw) =
                std::log2(std::max(map.solids.measure_clear(eyes, way, kFarthest), kNearest));
        }
    }
    return view;
}

// Stops early once the difference is above `most`.
float compare_turned(const View& a, const View& b, std::size_t turn, bool is_mirrored, float most) {
    float total = 0.0F;
    for (std::size_t row = 0; row < kViewPitches; ++row) {
        for (std::size_t yaw = 0; yaw < kViewYaws; ++yaw) {
            const std::size_t other =
                is_mirrored ? (turn + kViewYaws - yaw) % kViewYaws : (turn + yaw) % kViewYaws;
            total += std::abs(a[(row * kViewYaws) + yaw] - b[(row * kViewYaws) + other]);
        }
        if (total > most) {
            break;
        }
    }
    return total;
}

View sort_rows(View view) {
    for (std::size_t row = 0; row < kViewPitches; ++row) {
        std::ranges::sort(std::span(view).subspan(row * kViewYaws, kViewYaws));
    }
    return view;
}

// Returns the difference between a view and the most similar one, times its size.
float find_nearest(const View& view, const Look& look, float most) {
    constexpr float kRounding = 0.001F;
    const View sorted = sort_rows(view);
    for (std::size_t index = 0; index < look.views.size(); ++index) {
        const View& each = look.views.at(index);
        // However one of them is turned, they differ by at least as much as this.
        if (compare_turned(sorted, look.sorted.at(index), 0, false, most) > most + kRounding) {
            continue;
        }
        for (std::size_t turn = 0; turn < kViewYaws; ++turn) {
            most = std::min(most, compare_turned(view, each, turn, false, most));
            most = std::min(most, compare_turned(view, each, turn, true, most));
        }
    }
    return most;
}

} // namespace

std::vector<Look> gather_looks(const Map& map) {
    std::vector<Look> looks(map.space_count);
    for (SpotIndex index = 0; index < map.spots.size(); ++index) {
        const Spot& spot = map.spots.at(index);
        if (spot.space >= 0 && spot.x % kEvery == 0 && spot.z % kEvery == 0) {
            Look& look = looks.at(static_cast<std::size_t>(spot.space));
            look.views.push_back(gather_view(map, spot));
            look.sorted.push_back(sort_rows(look.views.back()));
            look.spots.push_back(index);
        }
    }
    return looks;
}

float measure_difference(const Look& room, const Look& other) {
    float total = 0.0F;
    for (const View& view : room.views) {
        total += find_nearest(view, other, std::numeric_limits<float>::max());
    }
    return room.views.empty() || other.views.empty()
               ? 0.0F
               : total / static_cast<float>(room.views.size() * std::tuple_size_v<View>);
}

float Memory::add(const Look& look) {
    float nearest = std::numeric_limits<float>::infinity();
    for (const Look& each : seen_) {
        nearest = std::min(nearest, measure_difference(look, each));
    }
    if (nearest >= kAlike) {
        seen_.push_back(look);
    }
    return nearest;
}

float Memory::compare(const View& view) const {
    float nearest = std::numeric_limits<float>::infinity();
    for (const Look& each : seen_) {
        nearest = find_nearest(view, each, nearest);
    }
    return nearest / static_cast<float>(std::tuple_size_v<View>);
}

} // namespace measure
