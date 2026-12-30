#pragma once

#include "sim/object.h"

#include "lua.h"

#include <span>
#include <string_view>

// The functions of `sim` and the fields of objects, which kinds' scripts use in
// their turns.
namespace sim {

// A function of `sim`, with its Luau type and description.
struct ScriptFunction {
    const char* name;
    lua_CFunction function;
    const char* type;
    std::string_view about;
};
[[nodiscard]] std::span<const ScriptFunction> get_script_functions();

// Scripts hold an object as its id, stored in a pointer that is never
// followed.
void push_object(lua_State* L, ObjectId id);
[[nodiscard]] ObjectId get_object(lua_State* L, int index);

void push_value(lua_State* L, const Value& value);

// Makes `object.NAME` read and set an object's values. Call before
// luaL_sandbox.
void add_object_fields(lua_State* L);
// Only makes them readable, with `read` as the metatable's __index.
void add_object_fields(lua_State* L, lua_CFunction read);

// Sets the turn that the functions act for, and returns the one before.
Turn* replace_turn(lua_State* L, Turn* turn);

} // namespace sim
