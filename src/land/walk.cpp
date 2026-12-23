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

// A way on foot is given up once this many corners have been looked at.
constexpr std::size_t kMostCorners = 400'000;

// How high the ground is at a cell's corner, in steps.
std::int32_t ground_at(const world::Land& land, std::int32_t x, std::int32_t z) {
    return land_top(land, world::make_position({x, 0, z}));
}

// Whether a cell's corner is in a box, seen from above, edges and all.
bool on(const world::Box& box, std::int32_t x, std::int32_t z) {
    return x >= box.low.x && x <= box.low.x + box.size.x && z >= box.low.z &&
           z <= box.low.z + box.size.z;
}

// The corners of a land's blocks, as the search for a way on foot goes over
// them: by how many blocks east and south of the middle of the world.
struct Corner {
    std::int32_t i = 0;
    std::int32_t j = 0;

    [[nodiscard]] std::uint64_t key() const {
        return (std::uint64_t{static_cast<std::uint32_t>(i)} << 32U) |
               static_cast<std::uint32_t>(j);
    }
};

// What the search for a way on foot knows of the land: how high each corner
// is, once it has been looked at, and whether it can be gone over at all.
class Footing {
public:
    Footing(const world::Land& land, const std::vector<world::Box>& blocked, Corner from, Corner to)
        : land_(land), blocked_(blocked), from_(from), to_(to) {}

    [[nodiscard]] world::Cell cell(Corner corner) const {
        return {corner.i * land_.block_size, 0, corner.j * land_.block_size};
    }

    // The height of the ground there, in steps.
    [[nodiscard]] std::int32_t height(Corner corner) {
        const auto [at, added] = heights_.try_emplace(corner.key(), 0);
        if (added) {
            const world::Cell over = cell(corner);
            at->second = ground_at(land_, over.x, over.z);
        }
        return at->second;
    }

    // Whether a corner may be gone over: either end may, and otherwise
    // whatever is in nothing blocked and in no hole.
    [[nodiscard]] bool open(Corner corner) const {
        if ((corner.i == from_.i && corner.j == from_.j) ||
            (corner.i == to_.i && corner.j == to_.j)) {
            return true;
        }
        const world::Cell over = cell(corner);
        const auto in = [&over](const world::Box& box) { return on(box, over.x, over.z); };
        return std::ranges::none_of(blocked_, in) && std::ranges::none_of(land_.holes, in);
    }

private:
    const world::Land& land_;
    const std::vector<world::Box>& blocked_;
    Corner from_;
    Corner to_;
    std::unordered_map<std::uint64_t, std::int32_t> heights_;
};

// Whether the step from one corner to the next can be walked, `across`
// metres apart.
bool walkable(std::int32_t from, std::int32_t to, float across) {
    const float rise = static_cast<float>(to - from) / static_cast<float>(world::kStepsPerMetre);
    return rise <= kWayUp * across;
}

// The corners of a way, as places to walk to: where it turns, and the last.
std::vector<world::Position> places_of(Footing& footing, const std::vector<Corner>& corners) {
    std::vector<world::Position> places;
    const auto metres = static_cast<float>(world::kStepsPerMetre);
    for (std::size_t at = 1; at < corners.size(); ++at) {
        const bool last = at + 1 == corners.size();
        if (!last) {
            const Corner a = corners.at(at - 1);
            const Corner b = corners.at(at);
            const Corner c = corners.at(at + 1);
            if (b.i - a.i == c.i - b.i && b.j - a.j == c.j - b.j) {
                continue;
            }
        }
        const Corner corner = corners.at(at);
        const float ground = static_cast<float>(footing.height(corner)) / metres;
        places.push_back(add_offset(make_position(footing.cell(corner)), {0.0F, ground, 0.0F}));
    }
    return places;
}

// How far apart two corners are, in blocks.
float apart(Corner a, Corner b) {
    return std::hypot(static_cast<float>(a.i - b.i), static_cast<float>(a.j - b.j));
}

// The search for a way on foot, from corner to corner of the land's blocks,
// the nearest first by how far it has gone and how far it has to go.
class WaySearch {
public:
    WaySearch(const world::Land& land, const std::vector<world::Box>& blocked, world::Cell from,
              world::Cell to, std::int32_t reach)
        : start_(corner_of(land, from)), goal_(corner_of(land, to)),
          footing_(land, blocked, start_, goal_),
          most_(apart(start_, goal_) +
                (static_cast<float>(reach) / static_cast<float>(land.block_size))),
          across_(static_cast<float>(land.block_size) * world::kCellSize) {}

    std::optional<std::vector<world::Position>> run() {
        open_.push({.guess = apart(start_, goal_), .gone = 0.0F, .corner = start_});
        best_.emplace(start_.key(), 0.0F);
        came_from_.emplace(start_.key(), start_);
        std::size_t looked = 0;
        while (!open_.empty() && looked < kMostCorners) {
            const Open here = open_.top();
            open_.pop();
            if (here.gone > best_.at(here.corner.key())) {
                continue;
            }
            looked += 1;
            if (here.corner.i == goal_.i && here.corner.j == goal_.j) {
                return places_of(footing_, way_back());
            }
            for (std::int32_t di = -1; di <= 1; ++di) {
                for (std::int32_t dj = -1; dj <= 1; ++dj) {
                    if (di != 0 || dj != 0) {
                        step(here, di, dj);
                    }
                }
            }
        }
        return std::nullopt;
    }

private:
    struct Open {
        float guess = 0.0F;
        float gone = 0.0F;
        Corner corner;
    };
    struct Later {
        bool operator()(const Open& a, const Open& b) const {
            return a.guess > b.guess;
        }
    };

    static Corner corner_of(const world::Land& land, world::Cell cell) {
        const std::int32_t block = land.block_size;
        return {
            .i = world::divide_down(cell.x + (block / 2), block),
            .j = world::divide_down(cell.z + (block / 2), block),
        };
    }

    // Goes on from a corner to the one `di` blocks east and `dj` south, if
    // that can be walked and is the shortest way there yet.
    void step(const Open& here, std::int32_t di, std::int32_t dj) {
        const Corner next{.i = here.corner.i + di, .j = here.corner.j + dj};
        const bool diagonal = di != 0 && dj != 0;
        if (!footing_.open(next) || apart(next, start_) + apart(next, goal_) > most_) {
            return;
        }
        // Not round the corner of something blocked.
        if (diagonal && (!footing_.open({.i = here.corner.i + di, .j = here.corner.j}) ||
                         !footing_.open({.i = here.corner.i, .j = here.corner.j + dj}))) {
            return;
        }
        const float length = diagonal ? std::numbers::sqrt2_v<float> : 1.0F;
        if (!walkable(footing_.height(here.corner), footing_.height(next), length * across_)) {
            return;
        }
        const float gone = here.gone + length;
        const auto [at, added] = best_.try_emplace(next.key(), gone);
        if (!added && at->second <= gone) {
            return;
        }
        at->second = gone;
        came_from_.insert_or_assign(next.key(), here.corner);
        open_.push({.guess = gone + apart(next, goal_), .gone = gone, .corner = next});
    }

    // The corners of the way found, from the start to the goal.
    [[nodiscard]] std::vector<Corner> way_back() const {
        std::vector<Corner> corners = {goal_};
        while (corners.back().i != start_.i || corners.back().j != start_.j) {
            corners.push_back(came_from_.at(corners.back().key()));
        }
        std::ranges::reverse(corners);
        return corners;
    }

    Corner start_;
    Corner goal_;
    Footing footing_;
    // How far round a way may go, in blocks, and how far apart corners are
    // side by side, in metres.
    float most_;
    float across_;
    std::priority_queue<Open, std::vector<Open>, Later> open_;
    std::unordered_map<std::uint64_t, Corner> came_from_;
    std::unordered_map<std::uint64_t, float> best_;
};

} // namespace

std::optional<std::vector<world::Position>> way_on_foot(const world::Land& land, world::Cell from,
                                                        world::Cell to,
                                                        const std::vector<world::Box>& blocked,
                                                        std::int32_t reach) {
    WaySearch search(land, blocked, from, to, reach);
    return search.run();
}

} // namespace land
