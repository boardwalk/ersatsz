#pragma once

#include "map.h"
#include "routes.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// Compares routes, to find out if a dungeon has choices that matter.
namespace measure {

// The things that make one route better than another.
struct Traits {
    double seconds = 0.0;
    int baddies = 0;
    int chests = 0;
    // The ticks in which a press works, for the hardest jump. kEasyTicks without one.
    float hardest_jump = 0.0F;
    // The most seconds that missing one jump costs.
    float worst_miss = 0.0F;
};

struct OtherWay {
    // The passage that it goes around.
    std::int32_t around = 0;
    Route route;
    Traits traits;
    // False if another way is at least as good at everything.
    bool is_real = false;
};

class Choices {
public:
    explicit Choices(const Map& map);

    [[nodiscard]] Traits get_traits(const Route& route) const;

    // Returns the share of a route's time that it spends apart from another. Only
    // stretches count from which it takes a while to change to the other.
    [[nodiscard]] double measure_apart(const Route& route, const Route& other) const;

    // Finds ways to the exit that go around one of the passages of a route.
    [[nodiscard]] std::vector<OtherWay> find_other_ways(const Route& route) const;

    [[nodiscard]] Explored find_reachable() const;

private:
    [[nodiscard]] float measure_miss(const Route& route, std::size_t step) const;

    const Map& map_;
    WaysBack back_;
    std::vector<float> to_exit_;
};

// In the order that the route first enters them.
[[nodiscard]] std::vector<std::int32_t> find_spaces(const Map& map, const Route& route);

} // namespace measure
