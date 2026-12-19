#pragma once

#include "host/link.h"
#include "world/map_land.h"
#include "world/places.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

// What goes between a host and a client as bytes, for when they are not in
// one program. Each thing asked or told is a record (record/value.h): a
// list of its name and what it holds, written as CBOR. Both ends are of
// the same build, so what a thing holds is whatever this build's is.
namespace host {

// What a client asks, as bytes; and what was asked, from bytes: nothing if
// they are not something a client asks.
[[nodiscard]] std::string wire_of(const Asked& asked);
[[nodiscard]] std::optional<Asked> asked_of(std::string_view wire);

// What a client is told, as bytes. Two things do not go as they are, since
// either end can make them: a level goes as its recipe, and a site as how
// it was placed. No bytes at all for a level that has no recipe.
[[nodiscard]] std::string wire_of(const Told& told);

// Reads what one client is told, from first to last: it makes the level
// again from its recipe, with the map of the world read from where it is
// given, and each site from how it was placed, which have to come in the
// order they were placed.
class Reading {
public:
    explicit Reading(std::string map_path);

    // What was told, from bytes: nothing if they are not something a
    // client is told, or what they are of cannot be made.
    [[nodiscard]] std::optional<Told> told(std::string_view wire);

private:
    std::string map_path_;
    // The land of the map the level is made from, if it is made from one,
    // kept for as long as this is; and the sites made so far.
    std::shared_ptr<const world::MapLand> map_;
    world::Places places_;
};

} // namespace host
