#pragma once

#include "game/simulation_types.h"
#include "places/places.h"
#include "sim/object.h"
#include "sim/objects.h"
#include "world/level.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// The objects that a level or a place has. The host adds the one that brings a place, and
// tells the partitions of the others, whose script decides what to make of them. Everything
// is in this header so that programs without a host can use it.
namespace game {

[[nodiscard]] inline PartitionMessage make_object_message(std::string kind,
                                                          const world::Position& at,
                                                          sim::Values values,
                                                          world::Orientation orientation = {}) {
    sim::set_value(values, "at", at);
    sim::set_value(values, "kind", std::move(kind));
    sim::set_value(values, "orientation", orientation);
    return {.at = at, .name = "make_object", .values = std::move(values)};
}

// Sending it again does nothing if the object is still there.
[[nodiscard]] inline PartitionMessage make_object_message(const world::LevelObject& content,
                                                          std::size_t index) {
    sim::Values values;
    for (const auto& [name, value] : content.values) {
        std::visit([&, &name = name](const auto& each) { sim::set_value(values, name, each); },
                   value);
    }
    sim::set_value(values, "index", static_cast<double>(index));
    return make_object_message(content.kind, content.position, std::move(values),
                               content.orientation);
}

// Every object of a level for a bot, which only walks, gets the value `for_bot`. The
// scripts decide what they do without.
[[nodiscard]] inline std::vector<PartitionMessage> make_object_messages(const world::Level& level,
                                                                        bool for_bot = false) {
    std::vector<PartitionMessage> messages;
    messages.reserve(level.objects.size());
    for (std::size_t index = 0; index < level.objects.size(); ++index) {
        messages.push_back(make_object_message(level.objects.at(index), index));
        if (for_bot) {
            sim::set_value(messages.back().values, "for_bot", true);
        }
    }
    return messages;
}

// The object lies on the ground at the corner of its area, and stays for good. Its
// script gave `outside` values for it, which follow from the placement and the land.
[[nodiscard]] inline sim::Object make_place_object(sim::ObjectId id,
                                                   const places::Placement& placement,
                                                   world::Cell origin,
                                                   const dungeon::Outside& outside) {
    sim::Values values;
    for (const auto& [name, value] : outside.values) {
        std::visit([&, &name = name](const auto& held) { sim::set_value(values, name, held); },
                   value);
    }
    sim::set_value(values, "claim",
                   world::convert_to_metres(world::make_cell(placement.area.size)));
    sim::set_value(values, "plan", placement.plan);
    sim::set_value(values, "seed", static_cast<double>(placement.seed));
    sim::set_value(values, sim::kDecaysAt, std::numeric_limits<double>::infinity());
    return {
        .id = id,
        .kind = placement.kind,
        .owner = {},
        .position = world::make_position(origin),
        .values = std::move(values),
        .velocity = {},
        .orientation = {},
        .angular_velocity = {},
    };
}

// Asks the partition of a lying object to put it somewhere else.
[[nodiscard]] inline PartitionMessage make_put_message(const sim::ObjectInfo& object,
                                                       const world::Position& to) {
    return {
        .at = object.position,
        .name = "put_object",
        .values = {{"object", object.id}, {"to", to}},
    };
}

// The part of a place's hash that a script can hold as a number.
[[nodiscard]] inline double make_stamp(std::uint64_t hash) {
    return static_cast<double>(hash >> 11U);
}

// For the objects of a place. Each has the place's own object as its `dungeon`, and
// `making` says which making of the place it is from.
[[nodiscard]] inline std::vector<PartitionMessage> make_place_messages(const places::Place& place,
                                                                       std::uint64_t hash) {
    std::vector<PartitionMessage> messages = make_object_messages(place.dungeon);
    for (PartitionMessage& each : messages) {
        sim::set_value(each.values, "dungeon", place.id);
        sim::set_value(each.values, "making", make_stamp(hash));
    }
    return messages;
}

// Tells the partition at `in` which making of a place is the current one, so that it can
// put right what is left of another. The values are those that the place gave its object.
[[nodiscard]] inline PartitionMessage make_place_made_message(const places::Place& place,
                                                              std::uint64_t hash, world::Cell in) {
    sim::Values values;
    for (const auto& [name, value] : place.outside.values) {
        std::visit([&, &name = name](const auto& held) { sim::set_value(values, name, held); },
                   value);
    }
    sim::set_value(values, "dungeon", place.id);
    sim::set_value(values, "making", make_stamp(hash));
    sim::set_value(values, "entrance", place.outside.entrance);
    return {.at = world::make_position(in), .name = "place_made", .values = std::move(values)};
}

} // namespace game
