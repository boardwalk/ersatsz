#pragma once

#include <string>

struct lua_State;

namespace interface {

// An event from the player's devices. The scripts only get the fields that
// belong to its kind.
struct Event {
    std::string kind;
    std::string name;
    std::string text;
    float x = 0.0F;
    float y = 0.0F;
    float value = 0.0F;
    bool repeated = false;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool pad = false; // from a gamepad
};

// Pushes it as a table with the fields of its kind.
void push_event(lua_State* L, const Event& event);

// The Luau types of all events.
[[nodiscard]] std::string write_event_types();

} // namespace interface
