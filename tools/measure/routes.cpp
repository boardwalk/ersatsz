#include "routes.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <set>
#include <utility>
#include <vector>

namespace measure {

namespace {

// Without this, players would jump over corners to save a moment.
constexpr double kJumpCare = 0.25; // seconds
// The window of a jump that counts as one ordinary jump.
constexpr double kOrdinaryWindow = 30.0; // ticks

// A blocked spot takes up the whole width of a passage or a walkway. In cells.
constexpr std::int32_t kBlockedAround = 6;
constexpr float kBlockedHeight = 4.0F;

template <typename Cost>
using Queue = std::priority_queue<std::pair<Cost, std::size_t>,
                                  std::vector<std::pair<Cost, std::size_t>>, std::greater<>>;

// Dijkstra's search over spots, together with the open doors and taken chests.
class Search {
public:
    Search(const Map& map, const Wish& wish)
        : map_(map), wish_(wish),
          used_(wish.wanted != 0 ? map.get_all_marks() : map.get_door_marks()),
          states_(map.spots.size() * (std::size_t{used_} + 1)) {}

    // `is_goal` gets a spot and the marks there.
    template <typename Goal>
    std::optional<Route> find(SpotIndex start, Marks marks, const Goal& is_goal) {
        Queue<double> open;
        const std::size_t first = get_state(start, marks);
        states_.at(first).cost = 0.0;
        open.emplace(0.0, first);
        while (!open.empty()) {
            const auto [cost, at] = open.top();
            open.pop();
            if (cost > states_.at(at).cost) {
                continue;
            }
            const auto spot = static_cast<SpotIndex>(at / (std::size_t{used_} + 1));
            const auto held = static_cast<Marks>(at % (std::size_t{used_} + 1));
            if (is_goal(spot, held)) {
                return make_route(at);
            }
            for (const Move& move : map_.get_moves(spot)) {
                take_move(open, at, spot, held, move);
            }
        }
        return std::nullopt;
    }

private:
    struct State {
        double cost = std::numeric_limits<double>::infinity();
        std::size_t before = 0;
        const Move* move = nullptr;
    };

    [[nodiscard]] std::size_t get_state(SpotIndex spot, Marks marks) const {
        return (spot * (std::size_t{used_} + 1)) + marks;
    }

    [[nodiscard]] double get_cost(const Spot& from, const Move& move) const {
        const Baddies met = map_.spots.at(move.to).danger & ~from.danger;
        auto cost = double{move.seconds};
        cost += wish_.taste.baddie_shot_first * std::popcount(met & from.above);
        cost += wish_.taste.baddie * std::popcount(met & ~from.above);
        if (move.window > 0.0F) {
            cost += kJumpCare + (wish_.taste.jump * kOrdinaryWindow / double{move.window});
        }
        cost += move.is_deadly ? wish_.taste.deadly_jump : 0.0;
        return cost;
    }

    [[nodiscard]] bool is_blocked(const Spot& spot) const {
        if (!wish_.blocked) {
            return false;
        }
        const Spot& middle = map_.spots.at(*wish_.blocked);
        return std::abs(spot.x - middle.x) <= kBlockedAround &&
               std::abs(spot.z - middle.z) <= kBlockedAround &&
               std::abs(spot.height - middle.height) <= kBlockedHeight;
    }

    void take_move(Queue<double>& open, std::size_t at, SpotIndex spot, Marks held,
                   const Move& move) {
        const Spot& to = map_.spots.at(move.to);
        if ((move.needs & ~held) != 0 || (wish_.avoids_pits && move.is_deadly) || is_blocked(to)) {
            return;
        }
        const Marks marks = held | ((move.gives | to.gives) & used_ & ~wish_.closed);
        State& next = states_.at(get_state(move.to, marks));
        const double cost = states_.at(at).cost + get_cost(map_.spots.at(spot), move);
        if (cost < next.cost) {
            next = {.cost = cost, .before = at, .move = &move};
            open.emplace(cost, get_state(move.to, marks));
        }
    }

    [[nodiscard]] Route make_route(std::size_t at) const {
        Route route;
        while (true) {
            const State& state = states_.at(at);
            route.spots.push_back(static_cast<SpotIndex>(at / (std::size_t{used_} + 1)));
            route.marks.push_back(static_cast<Marks>(at % (std::size_t{used_} + 1)));
            if (state.move == nullptr) {
                break;
            }
            route.moves.push_back(*state.move);
            at = state.before;
        }
        std::ranges::reverse(route.spots);
        std::ranges::reverse(route.marks);
        std::ranges::reverse(route.moves);
        return route;
    }

    const Map& map_;
    Wish wish_;
    Marks used_;
    std::vector<State> states_;
};

void count_events(const Map& map, Route& route) {
    for (std::size_t step = 0; step < route.moves.size(); ++step) {
        const Spot& from = map.spots.at(route.spots.at(step));
        const Spot& to = map.spots.at(route.spots.at(step + 1));
        route.seconds += double{route.moves.at(step).seconds};
        const Baddies met = to.danger & ~from.danger & ~route.met;
        route.met |= met;
        route.shot_first |= met & from.above;
        route.chests |= to.gives & ~map.get_door_marks();
    }
}

} // namespace

std::optional<Route> find_route(const Map& map, const Wish& wish) {
    std::optional<Route> route =
        Search(map, wish).find(map.start, 0, [&](SpotIndex spot, Marks marks) {
            return map.spots.at(spot).is_exit && (marks & wish.wanted) == wish.wanted;
        });
    if (route) {
        count_events(map, *route);
    }
    return route;
}

bool is_reachable(const Map& map, Marks closed, Marks wanted) {
    return Search(map, {.closed = closed})
        .find(map.start, 0,
              [&](SpotIndex spot, Marks marks) {
                  return wanted == 0 ? map.spots.at(spot).is_exit : (marks & wanted) == wanted;
              })
        .has_value();
}

std::optional<Route> find_fighting_route(const Map& map) {
    Route whole;
    whole.spots = {map.start};
    whole.marks = {0};
    Baddies met = map.spots.at(map.start).danger;
    for (bool finished = false; !finished;) {
        std::optional<Route> next = Search(map, {}).find(
            whole.spots.back(), whole.marks.back(),
            [&](SpotIndex spot, Marks) { return (map.spots.at(spot).danger & ~met) != 0; });
        if (!next) {
            finished = true;
            next = Search(map, {}).find(
                whole.spots.back(), whole.marks.back(),
                [&](SpotIndex spot, Marks) { return map.spots.at(spot).is_exit; });
        }
        if (!next) {
            return std::nullopt;
        }
        for (const SpotIndex spot : next->spots) {
            met |= map.spots.at(spot).danger;
        }
        whole.spots.insert(whole.spots.end(), next->spots.begin() + 1, next->spots.end());
        whole.marks.insert(whole.marks.end(), next->marks.begin() + 1, next->marks.end());
        whole.moves.insert(whole.moves.end(), next->moves.begin(), next->moves.end());
    }
    count_events(map, whole);
    return whole;
}

WaysBack::WaysBack(const Map& map) : map_(map), ways_(map.spots.size()) {
    for (SpotIndex from = 0; from < map.spots.size(); ++from) {
        for (const Move& move : map.get_moves(from)) {
            ways_.at(move.to).push_back({.from = from, .move = move});
        }
    }
}

std::size_t WaysBack::get_state(SpotIndex spot, Marks marks) const {
    return (spot * (std::size_t{map_.get_door_marks()} + 1)) + (marks & map_.get_door_marks());
}

std::vector<float> WaysBack::measure_open(const std::vector<SpotIndex>& goals) const {
    return measure(goals, false);
}

std::vector<float> WaysBack::measure_to_exit() const {
    std::vector<SpotIndex> goals;
    for (SpotIndex spot = 0; spot < map_.spots.size(); ++spot) {
        if (map_.spots.at(spot).is_exit) {
            goals.push_back(spot);
        }
    }
    return measure(goals, true);
}

std::vector<float> WaysBack::measure(const std::vector<SpotIndex>& goals, bool with_doors) const {
    const Marks used = with_doors ? map_.get_door_marks() : Marks{0};
    const std::size_t width = std::size_t{used} + 1;
    std::vector<float> seconds(map_.spots.size() * width, std::numeric_limits<float>::infinity());
    Queue<float> open;
    for (const SpotIndex goal : goals) {
        for (std::size_t marks = 0; marks < width; ++marks) {
            seconds.at((goal * width) + marks) = 0.0F;
            open.emplace(0.0F, (goal * width) + marks);
        }
    }
    while (!open.empty()) {
        const auto [cost, at] = open.top();
        open.pop();
        if (cost > seconds.at(at)) {
            continue;
        }
        const std::size_t spot = at / width;
        const auto marks = static_cast<Marks>(at % width);
        for (const Back& back : ways_.at(spot)) {
            const Marks given = (back.move.gives | map_.spots.at(spot).gives) & used;
            if ((marks & given) != given) {
                continue;
            }
            // Before the move, the player had these marks or any part of the new ones.
            for (std::size_t held = 0; held < width; ++held) {
                const bool is_possible =
                    (held | given) == marks && (back.move.needs & used & ~held) == 0;
                const std::size_t before = (back.from * width) + held;
                const float total = cost + back.move.seconds;
                if (is_possible && total < seconds.at(before)) {
                    seconds.at(before) = total;
                    open.emplace(total, before);
                }
            }
        }
    }
    return seconds;
}

Explored find_reachable(const Map& map, const WaysBack& back) {
    const std::vector<float> to_exit = back.measure_to_exit();
    std::set<SpotIndex> stuck;
    Explored explored;
    // Has no goal, so it goes everywhere.
    static_cast<void>(Search(map, {}).find(map.start, 0, [&](SpotIndex spot, Marks marks) {
        explored.shot_safely |= map.spots.at(spot).above;
        if (to_exit.at(back.get_state(spot, marks)) == std::numeric_limits<float>::infinity()) {
            stuck.insert(spot);
        }
        return false;
    }));
    explored.stuck_spots = stuck.size();
    return explored;
}

} // namespace measure
