#include "interface/script_values.h"

#include "lua.h"
#include "lualib.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

namespace interface {

namespace {

struct ValuePusher {
    lua_State* L;

    void operator()(record::Null /*null*/) const {
        lua_pushnil(L);
    }
    void operator()(bool boolean) const {
        lua_pushboolean(L, boolean ? 1 : 0);
    }
    template <typename Number>
        requires std::is_arithmetic_v<Number>
    void operator()(Number number) const {
        lua_pushnumber(L, static_cast<double>(number));
    }
    void operator()(const std::string& text) const {
        lua_pushlstring(L, text.data(), text.size());
    }
    void operator()(const record::Bytes& bytes) const {
        (*this)(bytes.bytes);
    }
    void operator()(const record::List& list) const {
        lua_createtable(L, static_cast<int>(list.items.size()), 0);
        for (const auto& [index, item] : std::views::enumerate(list.items)) {
            push_value(L, item);
            lua_rawseti(L, -2, static_cast<int>(index) + 1);
        }
    }
    // Leaves out empty fields.
    void operator()(const record::Map& map) const {
        lua_createtable(L, 0, static_cast<int>(map.get_fields().size()));
        for (const auto& [name, field] : map.get_fields()) {
            if (field.get_if<record::Null>() == nullptr) {
                push_value(L, field);
                lua_setfield(L, -2, name.c_str());
            }
        }
    }
};

// NOLINTNEXTLINE(misc-no-recursion): a value is made of values.
record::Value read_value_at_depth(lua_State* L, int index, int depth) {
    constexpr int kDeepest = 8;
    constexpr double kMostWhole = 9007199254740992.0;
    const int absolute = lua_absindex(L, index);
    switch (lua_type(L, absolute)) {
    case LUA_TBOOLEAN:
        return record::Value(lua_toboolean(L, absolute) != 0);
    case LUA_TNUMBER: {
        const double number = lua_tonumber(L, absolute);
        if (number != std::floor(number) || std::abs(number) > kMostWhole) {
            return record::Value(number);
        }
        return number < 0.0 ? record::Value(static_cast<std::int64_t>(number))
                            : record::Value(static_cast<std::uint64_t>(number));
    }
    case LUA_TSTRING: {
        std::size_t size = 0;
        const char* text = lua_tolstring(L, absolute, &size);
        return record::Value(std::string(text, size));
    }
    case LUA_TTABLE:
        break;
    default:
        return {};
    }
    if (depth >= kDeepest) {
        return {};
    }
    luaL_checkstack(L, 4, "a value from a script is nested too deeply");
    if (const int count = lua_objlen(L, absolute); count > 0) {
        record::List list;
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, absolute, i);
            list.items.push_back(read_value_at_depth(L, -1, depth + 1));
            lua_pop(L, 1);
        }
        return record::Value(std::move(list));
    }
    record::Map map;
    lua_pushnil(L);
    while (lua_next(L, absolute) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            map.set(lua_tostring(L, -2), read_value_at_depth(L, -1, depth + 1));
        }
        lua_pop(L, 1);
    }
    return record::Value(std::move(map));
}

} // namespace

void push_value(lua_State* L, const record::Value& value) {
    luaL_checkstack(L, 4, "a value is nested too deeply to pass to a script");
    std::visit(ValuePusher{L}, value.get_content());
}

record::Value read_value(lua_State* L, int index) {
    return read_value_at_depth(L, index, 0);
}

} // namespace interface
