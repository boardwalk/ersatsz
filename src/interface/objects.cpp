#include "interface/objects.h"

#include "lua.h"
#include "lualib.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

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

ObjectValue get_object_value(lua_State* L, int index) {
    switch (lua_type(L, index)) {
    case LUA_TBOOLEAN:
        return lua_toboolean(L, index) != 0;
    case LUA_TNUMBER:
        return lua_tonumber(L, index);
    case LUA_TSTRING:
        return std::string(lua_tostring(L, index));
    case LUA_TVECTOR: {
        const float* parts = lua_tovector(L, index);
        return render::Vec3(parts[0], parts[1], parts[2]);
    }
    case LUA_TLIGHTUSERDATA:
        return get_object(L, index);
    default:
        luaL_error(L, "a value cannot be a %s", luaL_typename(L, index));
    }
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

ObjectValues get_object_values(lua_State* L, int index) {
    ObjectValues values;
    if (lua_isnoneornil(L, index)) {
        return values;
    }
    luaL_checktype(L, index, LUA_TTABLE);
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        if (lua_type(L, -2) != LUA_TSTRING) {
            luaL_error(L, "a value needs a name");
        }
        values.emplace_back(lua_tostring(L, -2), get_object_value(L, lua_gettop(L)));
        lua_pop(L, 1);
    }
    return values;
}

int push_held_objects(lua_State* L) {
    const std::vector<sim::ObjectId> held =
        get_object_source(L).find_held_objects(get_object(L, 1));
    lua_createtable(L, static_cast<int>(held.size()), 0);
    for (std::size_t index = 0; index < held.size(); ++index) {
        push_object(L, held.at(index));
        lua_rawseti(L, -2, static_cast<int>(index) + 1);
    }
    return 1;
}

int push_object_values(lua_State* L) {
    lua_newtable(L);
    for (const auto& [name, value] : get_object_source(L).read_values(get_object(L, 1))) {
        std::visit(ValuePusher{L}, value);
        lua_setfield(L, -2, name.c_str());
    }
    return 1;
}

} // namespace interface
