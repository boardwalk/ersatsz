#pragma once

#include "places/places.h"
#include "places/trail.h"
#include "world/encoding.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// Saves and sends places and players.
namespace places {

template <typename Fields> void describe(Fields& fields, Placement& placement) {
    fields("kind", placement.kind);
    fields("plan", placement.plan);
    fields("area", placement.area);
    fields("seed", placement.seed);
}

// The stays are long, so they are written apart from the player: five numbers for each.
[[nodiscard]] inline std::vector<std::int64_t> write_stays(const Trail& trail) {
    std::vector<std::int64_t> numbers;
    numbers.reserve(trail.stays.size() * 5);
    for (const Stay& stay : trail.stays) {
        numbers.insert(numbers.end(),
                       {stay.at.x, stay.at.y, stay.at.z, stay.arrival_seconds, stay.seconds});
    }
    return numbers;
}

// Returns false if they are damaged.
[[nodiscard]] inline bool read_stays(const std::vector<std::int64_t>& numbers, Trail& trail) {
    trail.stays.clear();
    if (numbers.size() % 5 != 0) {
        return false;
    }
    for (std::size_t at = 0; at < numbers.size(); at += 5) {
        const auto is_cell = [](std::int64_t each) { return std::in_range<std::int32_t>(each); };
        const auto is_time = [](std::int64_t each) { return std::in_range<std::uint32_t>(each); };
        if (!is_cell(numbers[at]) || !is_cell(numbers[at + 1]) || !is_cell(numbers[at + 2]) ||
            !is_time(numbers[at + 3]) || !is_time(numbers[at + 4])) {
            return false;
        }
        trail.stays.push_back({
            .at = world::Cell(static_cast<std::int32_t>(numbers[at]),
                              static_cast<std::int32_t>(numbers[at + 1]),
                              static_cast<std::int32_t>(numbers[at + 2])),
            .arrival_seconds = static_cast<std::uint32_t>(numbers[at + 3]),
            .seconds = static_cast<std::uint32_t>(numbers[at + 4]),
        });
    }
    return true;
}

template <typename Fields> void describe(Fields& fields, Player& player) {
    fields("number", player.number);
    fields("name", player.name);
    fields("start", player.start);
    fields("places_entered", player.places_entered);
    fields("places_finished", player.places_finished);
    fields("seconds_played", player.trail.seconds_played);
}

} // namespace places
