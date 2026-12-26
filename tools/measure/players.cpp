#include "players.h"

#include "sim/sim.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace measure {

namespace {

// More seconds than a dungeon takes, so that the wish comes before the time.
constexpr double kAlways = 1e5;
constexpr double kSometimes = 1e3;

// A room that looks like one of this many before it is a repeat that anyone notices.
constexpr std::size_t kLast = 3;

std::vector<SeenRoom> compare_rooms(const Map& map, const Route& route) {
    const std::vector<Look> looks = gather_looks(map);
    std::vector<SeenRoom> rooms;
    Memory memory;
    for (const std::int32_t space : find_spaces(map, route)) {
        if (!std::cmp_less(space, map.room_count)) {
            continue;
        }
        const auto room = static_cast<std::size_t>(space);
        const Look& look = looks.at(room);
        float from_last = std::numeric_limits<float>::infinity();
        for (std::size_t back = 1; back <= std::min(kLast, rooms.size()); ++back) {
            from_last =
                std::min(from_last, measure_difference(look, rooms.at(rooms.size() - back).look));
        }
        const float difference = memory.add(look);
        rooms.push_back({
            .room = room,
            .look = look,
            .difference = difference,
            .difference_from_last = from_last,
        });
    }
    return rooms;
}

double measure_time_in_passages(const Map& map, const Route& route) {
    double seconds = 0.0;
    for (std::size_t step = 0; step < route.moves.size(); ++step) {
        const std::int32_t space = map.spots.at(route.spots.at(step)).space;
        seconds +=
            std::cmp_less(space, map.room_count) ? 0.0 : double{route.moves.at(step).seconds};
    }
    return seconds;
}

} // namespace

Played play(const Map& map) {
    const Choices choices(map);
    std::optional<Route> fastest = find_route(map, {});
    if (!fastest) {
        return {};
    }
    Played played;
    // A player who cannot have what it wants takes the fastest way.
    const auto add_player = [&](std::string_view name, const std::optional<Route>& found) {
        const Route& route = found ? *found : *fastest;
        played.players.push_back({
            .name = name,
            .route = route,
            .traits = choices.get_traits(route),
            .apart = choices.measure_apart(route, *fastest),
        });
    };
    add_player("hurried", fastest);
    // Its search counts a baddie again each time it comes near. So the hurried way can
    // turn out to have fewer.
    std::optional<Route> careful = find_route(map, {
                                                       .taste =
                                                           {
                                                               .baddie = kAlways,
                                                               .baddie_shot_first = kAlways,
                                                               .jump = kSometimes,
                                                               .deadly_jump = kAlways,
                                                           },
                                                   });
    if (careful && std::popcount(careful->met) > std::popcount(fastest->met)) {
        careful.reset();
    }
    add_player("careful", careful);
    add_player("shooter", find_route(map, {.taste = {.baddie = kAlways}}));
    add_player("greedy", find_route(map, {.wanted = map.get_all_marks() & ~map.get_door_marks()}));
    add_player("fighter", find_fighting_route(map));
    played.other_ways = choices.find_other_ways(*fastest);
    played.explored = choices.find_reachable();
    played.rooms = compare_rooms(map, played.players.back().route);
    played.needs_deadly_jump = !find_route(map, {.avoids_pits = true}).has_value();
    played.sights = measure_sights(map, *fastest);
    played.tasks = describe_tasks(map);
    played.offers = find_offers(map, *fastest);
    return played;
}

std::vector<Measure> make_measures(const Map& map, const Played& played) {
    const Player& hurried = played.players.at(0);
    const Player& careful = played.players.at(1);
    const Player& shooter = played.players.at(2);
    const Player& greedy = played.players.at(3);
    const Player& fighter = played.players.at(4);
    const auto entered =
        std::ranges::count_if(find_spaces(map, hurried.route), [&](std::int32_t space) {
            return std::cmp_less(space, map.room_count);
        });
    const auto get_share = [](double part, double whole) {
        return whole > 0.0 ? 100.0 * part / whole : 0.0;
    };
    const auto baddies = static_cast<double>(map.baddie_count);
    std::vector<Measure> measures;
    const auto add = [&](std::string_view name, std::string_view unit, double value) {
        measures.push_back({.name = name, .unit = unit, .value = value});
    };
    add("fastest way out", "s", hurried.traits.seconds);
    add("rooms it enters", "%",
        get_share(static_cast<double>(entered), static_cast<double>(map.room_count)));
    add("baddies it meets", "%", get_share(hurried.traits.baddies, baddies));
    add("its shortest time to press jump", "s",
        double{hurried.traits.hardest_jump} / sim::kTicksPerSecond);
    add("its worst missed jump", "s", double{hurried.traits.worst_miss});
    add("its jumps over a pit", "", static_cast<double>(hurried.traits.deadly_jumps));
    add("cannot be done without one", "", played.needs_deadly_jump ? 1.0 : 0.0);
    add("other ways out", "", static_cast<double>(played.other_ways.size()));
    add("other ways worth taking", "",
        static_cast<double>(std::ranges::count_if(played.other_ways, &OtherWay::is_real)));
    add("careful: apart from the fastest", "%", 100.0 * careful.apart);
    add("careful: baddies avoided", "",
        static_cast<double>(hurried.traits.baddies - careful.traits.baddies));
    add("shooter: apart from the fastest", "%", 100.0 * shooter.apart);
    add("baddies that can be shot safely", "%",
        get_share(std::popcount(played.explored.shot_safely), baddies));
    add("greedy: apart from the fastest", "%", 100.0 * greedy.apart);
    add("greedy: extra time for each chest", "s",
        (greedy.traits.seconds - hurried.traits.seconds) /
            static_cast<double>(std::max(map.chest_count, std::size_t{1})));
    const Offers& offers = played.offers;
    const auto detours = static_cast<double>(std::max(offers.detours.size(), std::size_t{1}));
    double seconds = 0.0;
    double met = 0.0;
    for (const Detour& detour : offers.detours) {
        seconds += detour.seconds;
        met += static_cast<double>(detour.baddies);
    }
    add("rooms that it skips", "%",
        get_share(static_cast<double>(offers.skipped_rooms), static_cast<double>(map.room_count)));
    add("skipped rooms with nothing to take", "%",
        get_share(static_cast<double>(offers.empty_rooms),
                  static_cast<double>(offers.skipped_rooms)));
    add("chests that it leaves behind", "", static_cast<double>(offers.detours.size()));
    add("time for one of them", "s", seconds / detours);
    add("baddies for one of them", "", met / detours);
    add("fighter: time to meet every baddie", "s", fighter.traits.seconds);
    const auto count_rooms = [&](auto&& is_counted) {
        return static_cast<double>(std::ranges::count_if(played.rooms, is_counted));
    };
    const auto rooms = static_cast<double>(played.rooms.size());
    add("fighter: time spent in passages", "%",
        get_share(measure_time_in_passages(map, fighter.route), fighter.traits.seconds));
    add("of other storeys, seen from a spot", "%", 100.0 * played.sights.other_storeys);
    add("way before the last room is seen", "%", 100.0 * played.sights.before_goal);
    add("rooms that look new", "%",
        get_share(count_rooms([](const SeenRoom& each) { return each.difference >= kAlike; }),
                  rooms));
    add("rooms like one of the last three", "%",
        get_share(
            count_rooms([](const SeenRoom& each) { return each.difference_from_last < kAlike; }),
            rooms));
    add("spots with no way out", "", static_cast<double>(played.explored.stuck_spots));
    return measures;
}

} // namespace measure
