#pragma once

#include <string>

struct lua_State;

namespace interface {

// Pushes the table for require("@settings"), which docs/interface.md explains.
void push_settings(lua_State* L);

// Luau's type checker and editors use this.
std::string write_settings_types();

} // namespace interface
