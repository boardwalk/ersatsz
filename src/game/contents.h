#pragma once

#include "assets/assets.h"
#include "game/carried.h"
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

// The kinds of object there are, and what the world says to have the objects
// of a level, or of a site, lie where they are to, and be gone. What an
// object is and does is its kind's to know (assets/kinds), and nothing here
// is about any one kind but the object that stands for a site. All of it is
// here in the header, for a program that has a simulation and no host to
// say the same.
namespace game {

// The rules of the kinds of object there are: the scripts in assets/kinds
// (sim/scripts.h). The host and whoever follows it have the same.
[[nodiscard]] inline sim::Kinds kinds() {
    return sim::scripted_kinds(assets::find("kinds"));
}

// What the world says to have an object lie somewhere: to the partition over
// where it is to lie, which makes it (assets/kinds/partition.luau).
[[nodiscard]] inline Heard laid(std::string kind, const world::Position& at, sim::Values carrying) {
    sim::set_value(carrying, "at", at);
    sim::set_value(carrying, "kind", std::move(kind));
    return {.at = at, .what = "lay", .with = std::move(carrying)};
}

// The same of the nth object of a level: once it lies there, saying so
// again makes no other.
[[nodiscard]] inline Heard laid(const world::Content& content, std::size_t nth) {
    sim::Values carrying;
    for (const auto& [name, value] : content.carrying) {
        std::visit([&, &name = name](const auto& each) { sim::set_value(carrying, name, each); },
                   value);
    }
    sim::set_value(carrying, "nth", static_cast<double>(nth));
    return laid(content.kind, content.at, std::move(carrying));
}

// All there is to say of a level's own objects, in order.
[[nodiscard]] inline std::vector<Heard> laid_out(const world::Level& level) {
    std::vector<Heard> said;
    said.reserve(level.contents.size());
    for (std::size_t nth = 0; nth < level.contents.size(); ++nth) {
        said.push_back(laid(level.contents.at(nth), nth));
    }
    return said;
}

// And of a site's: first the object that stands for the site, whose rule
// sees who goes into its dungeon and who comes out of it
// (assets/kinds/site.luau), at the lowest corner of its envelope; and then
// what is in it. Each carries the site's number.
[[nodiscard]] inline std::vector<Heard> laid_out(const places::PlacedSite& site) {
    const world::Box& envelope = site.placement.site.envelope;
    const world::Position low = world::position_of(envelope.low);
    const auto number = static_cast<double>(site.number);
    const world::Position out = world::position_of(site.placement.site.cutting.out);
    std::vector<Heard> said;
    said.push_back(laid("site", low,
                        {
                            {"out", world::from_to(low, out)},
                            {"site", number},
                            {"size", world::to_metres(envelope.size)},
                        }));
    for (Heard& each : laid_out(site.dungeon)) {
        sim::set_value(each.with, "site", number);
        said.push_back(std::move(each));
    }
    return said;
}

// What the world says when a site is no more, or is to be made again: to
// each partition it is over, which takes away what lies there of it. What
// somebody holds of it is left with them.
[[nodiscard]] inline std::vector<Heard> gone(const places::PlacedSite& site) {
    std::vector<Heard> said;
    for (const world::Sector column : places::columns_over(site.placement.site)) {
        said.push_back({
            .at = {.sector = column, .offset = {}},
            .what = "gone",
            .with = {{"site", static_cast<double>(site.number)}},
        });
    }
    return said;
}

} // namespace game
