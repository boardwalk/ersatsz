#pragma once

#include "record/value.h"

struct lua_State;

// Passes values between the game and the interface's scripts.
namespace interface {

void push_value(lua_State* L, const record::Value& value);

// A table with a first item becomes a list, and any other table a map.
[[nodiscard]] record::Value read_value(lua_State* L, int index);

} // namespace interface
