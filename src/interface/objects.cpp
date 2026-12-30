#include "interface/objects.h"

#include "lua.h"
#include "lualib.h"

#include <cstdint>
#include <string>
#include <variant>

namespace interface {

namespace {

struct ValuePusher {
    lua_State* L;

    void operator()(std::monostate /*nothing*/) const {
        lua_pushnil(L);
    }
    void operator()(bool boolean) const {
        lua_pushboolean(L, boolean ? 1 : 0);
    }
    void operator()(double number) const {
        lua_pushnumber(L, number);
    }
    void operator()(const std::string& text) const {
        lua_pushlstring(L, text.data(), text.size());
    }
    void operator()(const render::Vec3& vector) const {
        lua_pushvector(L, vector.x, vector.y, vector.z);
    }
    void operator()(sim::ObjectId object) const {
        push_object(L, object);
    }
};

// object.NAME
int read_object_field(lua_State* L) {
    const sim::ObjectId object = get_object(L, 1);
    const char* name = luaL_checkstring(L, 2);
    std::visit(ValuePusher{L}, get_object_source(L).read_object(object, name));
    return 1;
}

int format_object(lua_State* L) {
    const std::string digits = std::to_string(get_object(L, 1).value);
    lua_pushlstring(L, digits.data(), digits.size());
    return 1;
}

} // namespace

void add_object_fields(lua_State* L) {
    // All light userdata share one metatable.
    push_object(L, {});
    lua_createtable(L, 0, 2);
    lua_pushcfunction(L, read_object_field, "index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, format_object, "tostring");
    lua_setfield(L, -2, "__tostring");
    lua_setreadonly(L, -1, 1);
    lua_setmetatable(L, -2);
    lua_pop(L, 1);
}

void set_object_source(lua_State* L, const ObjectSource* source) {
    // Lua only stores it, and get_object_source makes it const again.
    lua_setthreaddata(lua_mainthread(L),
                      const_cast<ObjectSource*>(source)); // NOLINT(*-const-cast)
}

const ObjectSource& get_object_source(lua_State* L) {
    // Coroutines have their own state, so look in the main one.
    const auto* source = static_cast<const ObjectSource*>(lua_getthreaddata(lua_mainthread(L)));
    if (source == nullptr) {
        luaL_error(L, "objects can only be read in the frame function");
    }
    return *source;
}

void push_object(lua_State* L, sim::ObjectId object) {
    // NOLINTNEXTLINE(performance-no-int-to-ptr): the id is carried, not pointed at.
    lua_pushlightuserdata(L, reinterpret_cast<void*>(static_cast<std::uintptr_t>(object.value)));
}

sim::ObjectId get_object(lua_State* L, int index) {
    luaL_checktype(L, index, LUA_TLIGHTUSERDATA);
    return {reinterpret_cast<std::uintptr_t>(lua_tolightuserdata(L, index))};
}

} // namespace interface
