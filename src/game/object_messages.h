#pragma once

#include "game/simulation_types.h"
#include "land/land.h"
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

// The objects that a level or a site has. The host adds the one that brings a site, and
// tells the partitions of the others, whose script decides what to make of them. Everything
// is in this header so that programs without a host can use it.
namespace game {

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

// Everything here follows from the placement and the land. The object lies at the corner of
// the area, as low as the dungeon, and the offsets are from there. It stays for good.
[[nodiscard]] inline sim::Object make_site_object(places::SiteId id, std::string kind,
                                                  const places::Placement& placement,
                                                  const places::Site& site) {
    const world::Box& area = placement.area;
    const world::Cell corner(area.low.x, site.envelope.low.y, area.low.z);
    sim::Values values;
    sim::set_value(values, "claim", world::convert_to_metres(area.size));
    sim::set_value(values, "exit", world::convert_to_metres(site.cutting.exit - corner));
    sim::set_value(values, "inside_from", world::convert_to_metres(site.envelope.low - corner));
    sim::set_value(values, "inside_size", world::convert_to_metres(site.envelope.size));
    sim::set_value(values, "plan", placement.plan);
    sim::set_value(values, "seed", static_cast<double>(placement.seed));
    sim::set_value(values, sim::kDecaysAt, std::numeric_limits<double>::infinity());
    return {
        .id = id,
        .kind = std::move(kind),
        .owner = 0,
        .position = world::make_position(corner),
        .values = std::move(values),
        .velocity = {},
    };
}

// For the objects inside. Each has the site's own object as its `dungeon`.
[[nodiscard]] inline std::vector<PartitionMessage>
make_site_messages(const places::PlacedSite& site) {
    std::vector<PartitionMessage> messages = make_object_messages(site.dungeon);
    for (PartitionMessage& each : messages) {
        sim::set_value(each.values, "dungeon", sim::ObjectRef{.id = site.id});
    }
    return messages;
}

// Names a free place on the ground beside the site's entrance.
[[nodiscard]] inline PartitionMessage make_entrance_message(const world::Land& land,
                                                            const places::PlacedSite& site) {
    const world::Position corner = world::make_position(places::get_free_corner(site.site));
    const float ground = static_cast<float>(land::get_ground_height(land, corner)) /
                         static_cast<float>(world::kStepsPerMetre);
    const world::Position at = world::normalize(world::add_offset(corner, {0.0F, ground, 0.0F}));
    return {
        .at = at,
        .name = "site_entrance_placed",
        .values =
            {
                {"at", at},
                {"dungeon", sim::ObjectRef{.id = site.id}},
                {"plan", site.placement.plan},
            },
    };
}

} // namespace game
