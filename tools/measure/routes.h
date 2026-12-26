#pragma once

#include "map.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Finds the ways that different players take through a dungeon.
namespace measure {

// Seconds that a player would walk to avoid each of these.
struct Taste {
    double baddie = 0.0;
    double baddie_shot_first = 0.0; // from where it cannot come
    double jump = 0.0;              // more for harder ones
    double deadly_jump = 0.0;       // over a pit
};

struct Route {
    std::vector<SpotIndex> spots;
    std::vector<Move> moves;
    // At each spot.
    std::vector<Marks> marks;
    double seconds = 0.0;
    Baddies met = 0;
    Baddies shot_first = 0;
    // Chests beside the route, whether the player wants them or not.
    Marks chests = 0;
};

struct Wish {
    Taste taste = {};
    Marks wanted = 0;
    std::optional<SpotIndex> blocked = std::nullopt; // with all that is near it
    bool avoids_pits = false;
    Marks closed = 0; // that the player cannot get
};

// Goes from the entrance to the exit. Returns nothing if there is no way.
[[nodiscard]] std::optional<Route> find_route(const Map& map, const Wish& wish);

// Returns true if a player can get the marks in `wanted`, or without any, to the exit.
[[nodiscard]] bool is_reachable(const Map& map, Marks closed, Marks wanted);

// Goes up to the nearest baddie that it has not met, until it has met all that it
// can, and then to the exit.
[[nodiscard]] std::optional<Route> find_fighting_route(const Map& map);

class WaysBack {
public:
    explicit WaysBack(const Map& map);

    // Returns the seconds from every spot to the nearest of `goals`, with every door
    // open. Infinite if there is no way.
    [[nodiscard]] std::vector<float> measure_open(const std::vector<SpotIndex>& goals) const;
    // Returns the seconds to the exit for each spot and each set of open doors, in
    // the order of get_state().
    [[nodiscard]] std::vector<float> measure_to_exit() const;
    [[nodiscard]] std::size_t get_state(SpotIndex spot, Marks marks) const;

private:
    struct Back {
        SpotIndex from = 0;
        Move move;
    };
    [[nodiscard]] std::vector<float> measure(const std::vector<SpotIndex>& goals,
                                             bool with_doors) const;

    const Map& map_;
    std::vector<std::vector<Back>> ways_;
};

struct Explored {
    // Spots that a player can reach but not leave for the exit.
    std::size_t stuck_spots = 0;
    // Those that a player can shoot from somewhere, without them being able to come.
    Baddies shot_safely = 0;
};
[[nodiscard]] Explored find_reachable(const Map& map, const WaysBack& back);

} // namespace measure
