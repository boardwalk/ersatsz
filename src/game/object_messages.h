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

// The messages that create and remove the objects of a level or site. The
// scripts in assets/kinds handle them. Everything is in this header so that
// programs without a host can use it.
namespace game {

[[nodiscard]] inline sim::Kinds load_kinds() {
    return sim::load_kinds(assets::find("kinds"));
}

// Handled by assets/kinds/partition.luau.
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

[[nodiscard]] inline std::vector<PartitionMessage> make_object_messages(const world::Level& level) {
    std::vector<PartitionMessage> messages;
    messages.reserve(level.objects.size());
    for (std::size_t index = 0; index < level.objects.size(); ++index) {
        messages.push_back(make_object_message(level.objects.at(index), index));
    }
    return messages;
}

// Starts with the site's own object, which watches who enters and leaves
// (assets/kinds/site.luau).
[[nodiscard]] inline std::vector<PartitionMessage>
make_object_messages(const places::PlacedSite& site) {
    const world::Box& envelope = site.placement.site.envelope;
    const world::Position low = world::make_position(envelope.low);
    const auto number = static_cast<double>(site.number);
    const world::Position exit = world::make_position(site.placement.site.cutting.exit);
    std::vector<PartitionMessage> messages;
    messages.push_back(make_object_message("site", low,
                                           {
                                               {"exit", world::get_offset(low, exit)},
                                               {"site", number},
                                               {"size", world::convert_to_metres(envelope.size)},
                                           }));
    for (PartitionMessage& each : make_object_messages(site.dungeon)) {
        sim::set_value(each.values, "site", number);
        messages.push_back(std::move(each));
    }
    return messages;
}

// A spawner of baddies a few metres from a position, on the ground.
[[nodiscard]] inline PartitionMessage make_spawner_message(const world::Land& land,
                                                           const world::Position& near) {
    const world::Cell beside = world::get_cell(world::add_offset(near, {6.0F, 0.0F, 4.0F}));
    const std::int32_t ground =
        land::get_ground_height(land, world::make_position({beside.x, 0, beside.z}));
    const world::Position at = world::make_position(
        {beside.x, world::divide_down(ground, world::kStepsPerCell) + 1, beside.z});
    return make_object_message("spawner", at, {{"makes", std::string("baddie")}});
}

// It belongs to the site, and goes when the site does.
[[nodiscard]] inline PartitionMessage make_bind_point_message(const world::Land& land,
                                                              const places::PlacedSite& site) {
    constexpr float kWidth = 0.5F;
    constexpr float kHeight = 1.25F;
    constexpr float kDepth = 0.5F; // below the ground, which may slope
    const world::Position corner =
        world::make_position(places::get_bind_point_corner(site.placement.site));
    const float ground = static_cast<float>(land::get_ground_height(land, corner)) /
                         static_cast<float>(world::kStepsPerMetre);
    sim::Values values;
    sim::set_value(values, sim::kBox, world::Vec3(kWidth, kHeight + kDepth, kWidth));
    sim::set_value(values, "site", static_cast<double>(site.number));
    const world::Vec3 up(0.0F, ground - kDepth, 0.0F);
    return make_object_message("bind_point", world::normalize(world::add_offset(corner, up)),
                               std::move(values));
}

// Objects that somebody holds stay with them.
[[nodiscard]] inline std::vector<PartitionMessage>
make_removal_messages(const places::PlacedSite& site) {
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
