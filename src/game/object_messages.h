#pragma once

#include "assets/assets.h"
#include "game/simulation_types.h"
#include "places/places.h"
#include "sim/object.h"
#include "sim/scripts.h"
#include "world/level.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// The messages that create and remove the objects of a level or site. The
// scripts in assets/kinds handle them. Everything is in this header so that
// programs without a host can use it.
namespace game {

[[nodiscard]] inline sim::Kinds load_kinds() {
    return sim::scripted_kinds(assets::find("kinds"));
}

// Handled by assets/kinds/partition.luau.
[[nodiscard]] inline PartitionMessage
make_object_message(std::string kind, const world::Position& at, sim::Values carrying) {
    sim::set_value(carrying, "at", at);
    sim::set_value(carrying, "kind", std::move(kind));
    return {.at = at, .what = "lay", .with = std::move(carrying)};
}

// Sending it again does nothing if the object is still there.
[[nodiscard]] inline PartitionMessage make_object_message(const world::Content& content,
                                                          std::size_t nth) {
    sim::Values carrying;
    for (const auto& [name, value] : content.carrying) {
        std::visit([&, &name = name](const auto& each) { sim::set_value(carrying, name, each); },
                   value);
    }
    sim::set_value(carrying, "nth", static_cast<double>(nth));
    return make_object_message(content.kind, content.at, std::move(carrying));
}

[[nodiscard]] inline std::vector<PartitionMessage> make_object_messages(const world::Level& level) {
    std::vector<PartitionMessage> messages;
    messages.reserve(level.contents.size());
    for (std::size_t nth = 0; nth < level.contents.size(); ++nth) {
        messages.push_back(make_object_message(level.contents.at(nth), nth));
    }
    return messages;
}

// Starts with the site's own object, which watches who enters and leaves
// (assets/kinds/site.luau).
[[nodiscard]] inline std::vector<PartitionMessage>
make_object_messages(const places::PlacedSite& site) {
    const world::Box& envelope = site.placement.site.envelope;
    const world::Position low = world::position_of(envelope.low);
    const auto number = static_cast<double>(site.number);
    const world::Position out = world::position_of(site.placement.site.cutting.exit);
    std::vector<PartitionMessage> messages;
    messages.push_back(make_object_message("site", low,
                                           {
                                               {"out", world::from_to(low, out)},
                                               {"site", number},
                                               {"size", world::to_metres(envelope.size)},
                                           }));
    for (PartitionMessage& each : make_object_messages(site.dungeon)) {
        sim::set_value(each.with, "site", number);
        messages.push_back(std::move(each));
    }
    return messages;
}

// Objects that somebody holds stay with them.
[[nodiscard]] inline std::vector<PartitionMessage>
make_removal_messages(const places::PlacedSite& site) {
    std::vector<PartitionMessage> messages;
    for (const world::Sector column : places::columns_over(site.placement.site)) {
        messages.push_back({
            .at = {.sector = column, .offset = {}},
            .what = "gone",
            .with = {{"site", static_cast<double>(site.number)}},
        });
    }
    return messages;
}

} // namespace game
