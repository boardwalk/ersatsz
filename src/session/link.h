#pragma once

#include "game/seam.h"

#include <deque>

namespace session {

// The way between a host and a client: what each has said that the other
// has not taken yet, in the order it was said. A client does not reach into
// the host for what the world is, or to change it: it asks, and it is
// told, and each thing asked or told is whole in itself, with nothing in
// it that points into the host, so that it could as well go to another
// machine.
//
// A host may have several clients, each with a link of its own.
struct Link {
    std::deque<ClientMessage> asked;
    std::deque<HostMessage> told;
};

// Whether something may be lost on the way, and come out of order: what is
// soon out of date, and is said again or made up for. Everything else
// comes, in the order it was sent.
[[nodiscard]] inline bool may_be_lost(const ClientMessage& asked) {
    return std::holds_alternative<Input>(asked) || std::holds_alternative<LookUpdate>(asked) ||
           std::holds_alternative<FollowProgress>(asked);
}
[[nodiscard]] inline bool may_be_lost(const HostMessage& told) {
    return std::holds_alternative<TickUpdate>(told);
}

} // namespace session
