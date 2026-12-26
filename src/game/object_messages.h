#pragma once

#include "assets/assets.h"
#include "game/simulation_types.h"
#include "land/land.h"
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

// The messages that tell the partitions which objects a level has, and that a site
// was placed or removed. The partition's script decides what to make of them. Everything is in this
// header so that programs without a host can use it.
namespace game {

[[nodiscard]] inline sim::Kinds load_kinds() {
    return sim::load_kinds(assets::find("kinds"));
}

[[nodiscard]] inline PartitionMessage
make_object_message(std::string kind, const world::Position& at, sim::Values values) {
    sim::set_value(values, "at", at);
    sim::set_value(values, "kind", std::move(kind));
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
    return make_object_message(content.kind, content.position, std::move(values));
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

// The first one has the envelope's lowest corner and size, and the way from that corner
// to the exit. The others are for the dungeon's objects.
[[nodiscard]] inline std::vector<PartitionMessage>
make_site_messages(const places::PlacedSite& site) {
    const world::Box& envelope = site.placement.site.envelope;
    const world::Position low = world::make_position(envelope.low);
    const auto number = static_cast<double>(site.number);
    const world::Position exit = world::make_position(site.placement.site.cutting.exit);
    std::vector<PartitionMessage> messages;
    messages.push_back({
        .at = low,
        .name = "site_placed",
        .values =
            {
                {"at", low},
                {"exit", world::get_offset(low, exit)},
                {"site", number},
                {"size", world::convert_to_metres(envelope.size)},
            },
    });
    for (PartitionMessage& each : make_object_messages(site.dungeon)) {
        sim::set_value(each.values, "site", number);
        messages.push_back(std::move(each));
    }
    return messages;
}

// Names a free place on the ground beside the site's entrance.
[[nodiscard]] inline PartitionMessage make_entrance_message(const world::Land& land,
                                                            const places::PlacedSite& site) {
    const world::Position corner =
        world::make_position(places::get_free_corner(site.placement.site));
    const float ground = static_cast<float>(land::get_ground_height(land, corner)) /
                         static_cast<float>(world::kStepsPerMetre);
    const world::Position at = world::normalize(world::add_offset(corner, {0.0F, ground, 0.0F}));
    return {
        .at = at,
        .name = "site_entrance_placed",
        .values = {{"at", at}, {"site", static_cast<double>(site.number)}},
    };
}

// Objects that somebody holds stay with them.
[[nodiscard]] inline std::vector<PartitionMessage>
make_removal_messages(const places::KnownSite& site) {
    std::vector<PartitionMessage> messages;
    for (const world::Sector column : places::get_site_columns(site.placement.site)) {
        messages.push_back({
            .at = {.sector = column, .offset = {}},
            .name = "remove_site_objects",
            .values = {{"site", static_cast<double>(site.number)}},
        });
    }
    return messages;
}

} // namespace game
