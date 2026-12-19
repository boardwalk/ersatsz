#pragma once

#include "session/link.h"

#include <optional>
#include <string>
#include <string_view>

// What goes between a host and a client as bytes, for when they are not in
// one program. Each thing asked or told is a list of its name and what it
// holds (record/named.h), written as CBOR. Both ends are of the same build,
// so what a thing holds is whatever this build's is.
//
// Nothing here knows the kinds there are: each says its own name and what
// it holds, the machinery's (session/kept.h) and the game's (game/kept.h)
// alike.
namespace session {

// What a client asks, as bytes; and what was asked, from bytes: nothing if
// they are not something a client asks.
[[nodiscard]] std::string wire_of(const Asked& asked);
[[nodiscard]] std::optional<Asked> asked_of(std::string_view wire);

// What a client is told, as bytes: none at all for what the game says
// cannot go as bytes.
[[nodiscard]] std::string wire_of(const Told& told);

// Reads what one client is told, from first to last. What the game does
// not send whole it makes whole again as it arrives (game::Arrival), with
// the map of the world read from where this is given.
class Reading {
public:
    explicit Reading(std::string map_path);

    // What was told, from bytes: nothing if they are not something a
    // client is told, or what they are of cannot be made.
    [[nodiscard]] std::optional<Told> told(std::string_view wire);

private:
    game::Arrival arrival_;
};

} // namespace session
