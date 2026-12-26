#include "tasks.h"

#include "choices.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace measure {

namespace {

// Returns the keys that nobody gets out without.
Marks find_needed_keys(const Map& map) {
    Marks needed = 0;
    for (const Gift& gift : map.gifts) {
        const bool is_key = (gift.mark & map.get_door_marks()) != 0;
        needed |= is_key && !is_reachable(map, gift.mark, 0) ? gift.mark : 0;
    }
    return needed;
}

std::string count_objects(std::ptrdiff_t count, const std::string& name) {
    return count == 1 ? name : std::format("{} {}s", count, name);
}

std::string describe_keys(const Map& map, Marks keys) {
    const std::ptrdiff_t carried = std::ranges::count_if(
        map.gifts, [&](const Gift& gift) { return gift.is_carried && (gift.mark & keys) != 0; });
    const std::ptrdiff_t lying = std::popcount(keys) - carried;
    std::string text = carried > 0 ? count_objects(carried, "baddie's key") : "";
    if (lying > 0) {
        text += (text.empty() ? "" : " + ") + count_objects(lying, "key");
    }
    return text;
}

} // namespace

std::string describe_tasks(const Map& map) {
    std::string text;
    Marks left = find_needed_keys(map);
    while (left != 0) {
        // The keys that can be reached before any other of them is used.
        Marks now = 0;
        for (Marks rest = left; rest != 0; rest &= rest - 1) {
            const Marks mark = rest & (~rest + 1);
            now |= is_reachable(map, left & ~mark, mark) ? mark : 0;
        }
        if (now == 0) {
            break;
        }
        const std::ptrdiff_t doors = std::ranges::count_if(map.door_marks, [&](Marks door) {
            return (door & now) != 0 && (door & left & ~now) == 0;
        });
        text += describe_keys(map, now) + ", ";
        if (doors > 0) {
            text += count_objects(doors, "door") + ", ";
        }
        left &= ~now;
    }
    return text + "exit";
}

Offers find_offers(const Map& map, const Route& fastest) {
    Offers offers;
    for (std::size_t chest = 0; chest < map.chest_count; ++chest) {
        const auto mark = Marks{1} << (map.door_mark_count + chest);
        if ((fastest.chests & mark) != 0) {
            continue;
        }
        if (const std::optional<Route> route = find_route(map, {.wanted = mark})) {
            offers.detours.push_back({
                .seconds = route->seconds - fastest.seconds,
                .baddies = std::popcount(route->met) - std::popcount(fastest.met),
            });
        }
    }
    std::vector<char> has_gift(map.room_count, 0);
    for (const Spot& spot : map.spots) {
        if (spot.gives != 0 && spot.space >= 0 && std::cmp_less(spot.space, map.room_count)) {
            has_gift.at(static_cast<std::size_t>(spot.space)) = 1;
        }
    }
    const std::vector<std::int32_t> entered = find_spaces(map, fastest);
    for (const auto [room, gift] : std::views::enumerate(has_gift)) {
        if (!std::ranges::contains(entered, static_cast<std::int32_t>(room))) {
            offers.skipped_rooms += 1;
            offers.empty_rooms += gift == 0 ? 1 : 0;
        }
    }
    return offers;
}

} // namespace measure
