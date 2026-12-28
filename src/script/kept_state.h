#pragma once

#include "lua.h"

#include <optional>
#include <string>
#include <string_view>

// Scripts that must do the same on every machine may keep nothing between calls. Only
// the values of objects are saved, sent and rolled back.
namespace script {

struct OuterAssignment {
    std::string variable;
    unsigned line = 0; // from 1
};

// Finds the first place where a function sets a variable of a function or file around
// it. That is the one way to keep something that `freeze` cannot prevent.
[[nodiscard]] std::optional<OuterAssignment> find_outer_assignment(std::string_view source);

// Makes every table read-only that the value on top of the stack leads to, also through
// functions. These scripts have no buffers, which cannot be made read-only.
void freeze(lua_State* L);

} // namespace script
