#pragma once

#include "game/seam.h"

#include <deque>

// Messages between a host and one client, in the order they were sent.
namespace session {

struct Link {
    std::deque<ClientMessage> to_host;
    std::deque<HostMessage> to_client;
};

// These are soon out of date, and are sent again or replaced by newer ones.
// All others arrive in order.
[[nodiscard]] inline bool can_be_lost(const ClientMessage& message) {
    return std::holds_alternative<Input>(message) ||
           std::holds_alternative<FollowProgress>(message);
}
[[nodiscard]] inline bool can_be_lost(const HostMessage& message) {
    return std::holds_alternative<SharedUpdate>(message) || std::holds_alternative<Lead>(message);
}

// Returns null for any other message.
[[nodiscard]] inline const TickUpdate* find_update(const HostMessage& message) {
    const auto* shared = std::get_if<SharedUpdate>(&message);
    return shared != nullptr ? shared->update.get() : nullptr;
}

} // namespace session
