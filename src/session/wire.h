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
// it holds, the machinery's (session/kept.h) and the game's (game/encoding.h)
// alike.
namespace session {

// What a client asks, as bytes; and what was asked, from bytes: nothing if
// they are not something a client asks.
[[nodiscard]] std::string wire_of(const ClientMessage& asked);
[[nodiscard]] std::optional<ClientMessage> asked_of(std::string_view wire);

// What a client is told, as bytes: none at all for what the game says
// cannot go as bytes.
[[nodiscard]] std::string wire_of(const HostMessage& told);

// What is likely to come up in what goes as bytes, for the transport to
// pack its packets with (net/pack.h): one of each thing that is asked or
// told, with nothing in it, one after another, which is every name there
// is in the order it goes. It is made from the kinds there are, so it is
// never behind them, and is the same at both ends of one build.
[[nodiscard]] std::string wire_dictionary();

// Reads what one client is told, from first to last. What the game does
// not send whole it makes whole again as it arrives (game::MessageRestorer), with
// the map of the world read from where this is given.
class Reading {
public:
    explicit Reading(std::string map_path);

    // What was told, from bytes: nothing if they are not something a
    // client is told, or what they are of cannot be made.
    [[nodiscard]] std::optional<HostMessage> told(std::string_view wire);

private:
    game::MessageRestorer arrival_;
};

} // namespace session
