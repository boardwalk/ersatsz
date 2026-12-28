#include "land/walk.h"

#include "land/land.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <queue>
#include <unordered_map>
#include <utility>
#include <vector>

namespace land {

namespace {

constexpr std::size_t kMaxCorners = 400'000;

std::int32_t get_corner_height(const world::Land& land, std::int32_t x, std::int32_t z) {
    return get_ground_height(land, world::make_position({x, 0, z}));
}

// Seen from above, edges included.
bool is_inside(const world::Area& box, std::int32_t x, std::int32_t z) {
    return x >= box.low.x && x <= box.low.x + box.size.x && z >= box.low.z &&
           z <= box.low.z + box.size.z;
}

// A corner of the land's blocks, in blocks from the middle of the world.
struct Corner {
    std::int32_t i = 0;
    std::int32_t j = 0;

    [[nodiscard]] std::uint64_t get_key() const {
        return (std::uint64_t{static_cast<std::uint32_t>(i)} << 32U) |
               static_cast<std::uint32_t>(j);
    }
};

class PathGround {
public:
    PathGround(const world::Land& land, const std::vector<world::Area>& blocked, Corner from,
               Corner to)
        : land_(land), blocked_(blocked), from_(from), to_(to) {}

    [[nodiscard]] world::Cell get_corner_cell(Corner corner) const {
        return {corner.i * land_.block_size, 0, corner.j * land_.block_size};
    }

    [[nodiscard]] std::int32_t get_height(Corner corner) {
        const auto [entry, is_new] = heights_.try_emplace(corner.get_key(), 0);
        if (is_new) {
            const world::Cell cell = get_corner_cell(corner);
            entry->second = get_corner_height(land_, cell.x, cell.z);
        }
        return entry->second;
    }

    // The two ends are always open.
    [[nodiscard]] bool is_open(Corner corner) const {
        if ((corner.i == from_.i && corner.j == from_.j) ||
            (corner.i == to_.i && corner.j == to_.j)) {
            return true;
        }
        const world::Cell cell = get_corner_cell(corner);
        const auto contains = [&cell](const world::Area& box) {
            return is_inside(box, cell.x, cell.z);
        };
        return std::ranges::none_of(blocked_, contains) &&
               std::ranges::none_of(land_.holes, contains);
    }

private:
    const world::Land& land_;
    const std::vector<world::Area>& blocked_;
    Corner from_;
    Corner to_;
    std::unordered_map<std::uint64_t, std::int32_t> heights_;
};

bool can_walk(std::int32_t from, std::int32_t to, float distance) {
    const float rise = static_cast<float>(to - from) / static_cast<float>(world::kStepsPerMetre);
    return rise <= kMaxSlope * distance;
}

// Keeps only the corners where the path turns, and the last.
std::vector<world::Position> make_places(PathGround& path_ground,
                                         const std::vector<Corner>& corners) {
    std::vector<world::Position> places;
    const auto steps_per_metre = static_cast<float>(world::kStepsPerMetre);
    for (std::size_t i = 1; i < corners.size(); ++i) {
        const bool is_last = i + 1 == corners.size();
        if (!is_last) {
            const Corner a = corners.at(i - 1);
            const Corner b = corners.at(i);
            const Corner c = corners.at(i + 1);
            if (b.i - a.i == c.i - b.i && b.j - a.j == c.j - b.j) {
                continue;
            }
        }
        const Corner corner = corners.at(i);
        const float ground = static_cast<float>(path_ground.get_height(corner)) / steps_per_metre;
        places.push_back(
            add_offset(make_position(path_ground.get_corner_cell(corner)), {0.0F, ground, 0.0F}));
    }
    return places;
}

float get_distance(Corner a, Corner b) {
    return std::hypot(static_cast<float>(a.i - b.i), static_cast<float>(a.j - b.j));
}

// An A* search over the corners of the blocks.
class PathSearch {
public:
    PathSearch(const world::Land& land, const std::vector<world::Area>& blocked, world::Cell from,
               world::Cell to, std::int32_t reach)
        : start_(find_corner(land, from)), goal_(find_corner(land, to)),
          ground_(land, blocked, start_, goal_),
          max_distance_(get_distance(start_, goal_) +
                        (static_cast<float>(reach) / static_cast<float>(land.block_size))),
          block_width_(static_cast<float>(land.block_size) * world::kCellSize) {}

    std::optional<std::vector<world::Position>> run() {
        queue_.push({.guess = get_distance(start_, goal_), .distance = 0.0F, .corner = start_});
        distances_.emplace(start_.get_key(), 0.0F);
        previous_.emplace(start_.get_key(), start_);
        std::size_t visited_count = 0;
        while (!queue_.empty() && visited_count < kMaxCorners) {
            const Open current = queue_.top();
            queue_.pop();
            if (current.distance > distances_.at(current.corner.get_key())) {
                continue;
            }
            visited_count += 1;
            if (current.corner.i == goal_.i && current.corner.j == goal_.j) {
                return make_places(ground_, collect_path());
            }
            for (std::int32_t di = -1; di <= 1; ++di) {
                for (std::int32_t dj = -1; dj <= 1; ++dj) {
                    if (di != 0 || dj != 0) {
                        try_step(current, di, dj);
                    }
                }
            }
        }
        return std::nullopt;
    }

private:
    struct Open {
        float guess = 0.0F;
        float distance = 0.0F;
        Corner corner;
    };
    struct Later {
        bool operator()(const Open& a, const Open& b) const {
            return a.guess > b.guess;
        }
    };

    static Corner find_corner(const world::Land& land, world::Cell cell) {
        const std::int32_t block = land.block_size;
        return {
            .i = world::divide_down(cell.x + (block / 2), block),
            .j = world::divide_down(cell.z + (block / 2), block),
        };
    }

    void try_step(const Open& here, std::int32_t di, std::int32_t dj) {
        const Corner next{.i = here.corner.i + di, .j = here.corner.j + dj};
        const bool is_diagonal = di != 0 && dj != 0;
        if (!ground_.is_open(next) ||
            get_distance(next, start_) + get_distance(next, goal_) > max_distance_) {
            return;
        }
        // Never cut the corner of something blocked.
        if (is_diagonal && (!ground_.is_open({.i = here.corner.i + di, .j = here.corner.j}) ||
                            !ground_.is_open({.i = here.corner.i, .j = here.corner.j + dj}))) {
            return;
        }
        const float length = is_diagonal ? std::numbers::sqrt2_v<float> : 1.0F;
        if (!can_walk(ground_.get_height(here.corner), ground_.get_height(next),
                      length * block_width_)) {
            return;
        }
        const float distance = here.distance + length;
        const auto [entry, is_new] = distances_.try_emplace(next.get_key(), distance);
        if (!is_new && entry->second <= distance) {
            return;
        }
        entry->second = distance;
        previous_.insert_or_assign(next.get_key(), here.corner);
        queue_.push(
            {.guess = distance + get_distance(next, goal_), .distance = distance, .corner = next});
    }

    [[nodiscard]] std::vector<Corner> collect_path() const {
        std::vector<Corner> corners = {goal_};
        while (corners.back().i != start_.i || corners.back().j != start_.j) {
            corners.push_back(previous_.at(corners.back().get_key()));
        }
        std::ranges::reverse(corners);
        return corners;
    }

    Corner start_;
    Corner goal_;
    PathGround ground_;
    float max_distance_;
    float block_width_;
    std::priority_queue<Open, std::vector<Open>, Later> queue_;
    std::unordered_map<std::uint64_t, Corner> previous_;
    std::unordered_map<std::uint64_t, float> distances_;
};

} // namespace

std::optional<std::vector<world::Position>> find_path(const world::Land& land, world::Cell from,
                                                      world::Cell to,
                                                      const std::vector<world::Area>& blocked,
                                                      std::int32_t reach) {
    PathSearch search(land, blocked, from, to, reach);
    return search.run();
}

} // namespace land
