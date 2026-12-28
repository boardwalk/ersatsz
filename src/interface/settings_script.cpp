#include "interface/settings_script.h"

#include "settings/settings.h"

#include "lua.h"
#include "lualib.h"

#include <array>
#include <cstring>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>

namespace interface {

namespace {

struct ValuePusher {
    lua_State* L;

    void operator()(double number) const {
        lua_pushnumber(L, number);
    }
    void operator()(bool boolean) const {
        lua_pushboolean(L, boolean ? 1 : 0);
    }
    void operator()(const std::string& text) const {
        lua_pushlstring(L, text.data(), text.size());
    }
    // Key bindings are lists, and have a screen of their own.
    void operator()(const settings::Value::Texts& /*texts*/) const {
        lua_pushnil(L);
    }
    void operator()(const settings::Value::Other& /*other*/) const {
        lua_pushnil(L);
    }
};

void push_value(lua_State* L, const settings::Value& value) {
    std::visit(ValuePusher{L}, value.content);
}

const char* get_kind_name(settings::Description::Kind kind) {
    switch (kind) {
    case settings::Description::Kind::Number:
        return "number";
    case settings::Description::Kind::Boolean:
        return "boolean";
    case settings::Description::Kind::Choice:
        return "choice";
    case settings::Description::Kind::Texts:
        break;
    }
    return "number";
}

void push_setting(lua_State* L, const settings::Setting& setting) {
    lua_createtable(L, 0, 10);
    lua_pushstring(L, setting.get_key());
    lua_setfield(L, -2, "key");
    lua_pushstring(L, setting.get_help());
    lua_setfield(L, -2, "help");
    const settings::Description description = setting.describe();
    lua_pushstring(L, get_kind_name(description.kind));
    lua_setfield(L, -2, "kind");
    // One that waits for the next start shows what was chosen, not what is in use.
    const bool is_at_start = setting.get_reload() == settings::Reload::AtStart;
    push_value(L, is_at_start ? setting.get_prepared() : setting.get_current());
    lua_setfield(L, -2, "value");
    push_value(L, setting.get_default());
    lua_setfield(L, -2, "default");
    lua_pushboolean(L, is_at_start ? 1 : 0);
    lua_setfield(L, -2, "at_start");
    if (description.kind == settings::Description::Kind::Number) {
        lua_pushnumber(L, static_cast<double>(description.min));
        lua_setfield(L, -2, "min");
        lua_pushnumber(L, static_cast<double>(description.max));
        lua_setfield(L, -2, "max");
        lua_pushboolean(L, description.whole ? 1 : 0);
        lua_setfield(L, -2, "whole");
    } else if (description.kind == settings::Description::Kind::Choice) {
        lua_createtable(L, static_cast<int>(description.names.size()), 0);
        for (const auto& [index, name] : std::views::enumerate(description.names)) {
            lua_pushstring(L, name.c_str());
            lua_rawseti(L, -2, static_cast<int>(index) + 1);
        }
        lua_setfield(L, -2, "names");
    }
}

int push_sections(lua_State* L) {
    const auto sections = settings::collect_settings();
    lua_createtable(L, static_cast<int>(sections.size()), 0);
    for (const auto& [index, each] : std::views::enumerate(sections)) {
        const auto& [section, members] = each;
        lua_createtable(L, 0, 3);
        lua_pushstring(L, section->get_name());
        lua_setfield(L, -2, "name");
        lua_pushstring(L, section->get_help());
        lua_setfield(L, -2, "help");
        lua_createtable(L, static_cast<int>(members.size()), 0);
        for (const auto& [place, member] : std::views::enumerate(members)) {
            push_setting(L, *member);
            lua_rawseti(L, -2, static_cast<int>(place) + 1);
        }
        lua_setfield(L, -2, "settings");
        lua_rawseti(L, -2, static_cast<int>(index) + 1);
    }
    return 1;
}

int set(lua_State* L) {
    const char* section_name = luaL_checkstring(L, 1);
    const char* key = luaL_checkstring(L, 2);
    settings::Value value;
    switch (lua_type(L, 3)) {
    case LUA_TNUMBER:
        value.content = lua_tonumber(L, 3);
        break;
    case LUA_TBOOLEAN:
        value.content = lua_toboolean(L, 3) != 0;
        break;
    case LUA_TSTRING:
        value.content = std::string(lua_tostring(L, 3));
        break;
    default:
        value.content = settings::Value::Other{luaL_typename(L, 3)};
        break;
    }
    const bool keep = lua_toboolean(L, 4) != 0;
    for (const auto& [section, members] : settings::collect_settings()) {
        if (std::strcmp(section->get_name(), section_name) != 0) {
            continue;
        }
        for (const settings::Setting* setting : members) {
            if (std::strcmp(setting->get_key(), key) == 0) {
                const std::optional<std::string> error = settings::set(*setting, value, keep);
                lua_pushboolean(L, error ? 0 : 1);
                if (error) {
                    lua_pushstring(L, error->c_str());
                    return 2;
                }
                return 1;
            }
        }
    }
    lua_pushboolean(L, 0);
    lua_pushfstring(L, "%s.%s is not a setting", section_name, key);
    return 2;
}

int push_change_count(lua_State* L) {
    lua_pushnumber(L, static_cast<double>(settings::count_changes()));
    return 1;
}

// `type` is the Luau type.
struct Function {
    const char* name;
    lua_CFunction function;
    const char* type;
};
constexpr std::array<Function, 3> kFunctions = {
    Function{.name = "list", .function = push_sections, .type = "() -> { Section }"},
    Function{
        .name = "set",
        .function = set,
        .type = "(section: string, key: string, value: number | boolean | string, keep: "
                "boolean?) -> (boolean, string?)",
    },
    Function{.name = "count_changes", .function = push_change_count, .type = "() -> number"},
};

} // namespace

void push_settings(lua_State* L) {
    lua_newtable(L);
    for (const Function& function : kFunctions) {
        lua_pushcfunction(L, function.function, function.name);
        lua_setfield(L, -2, function.name);
    }
    lua_setreadonly(L, -1, 1);
}

std::string write_settings_types() {
    std::string types = R"(--!strict
-- The types of require("@settings"), for the type checker and for editors.
-- `ersatsz-luaucheck --write` generates this file from src/interface.
-- docs/interface.md explains the functions.

export type NumberSetting = {
    kind: "number",
    key: string,
    help: string,
    at_start: boolean,
    value: number,
    default: number,
    min: number,
    max: number,
    whole: boolean,
}
export type BooleanSetting = {
    kind: "boolean",
    key: string,
    help: string,
    at_start: boolean,
    value: boolean,
    default: boolean,
}
export type ChoiceSetting = {
    kind: "choice",
    key: string,
    help: string,
    at_start: boolean,
    value: string,
    default: string,
    names: { string },
}
export type Setting = NumberSetting | BooleanSetting | ChoiceSetting
export type Section = { name: string, help: string, settings: { Setting } }

export type Settings = {
)";
    for (const Function& function : kFunctions) {
        types += "    ";
        types += function.name;
        types += ": ";
        types += function.type;
        types += ",\n";
    }
    types += "}\n\nreturn (nil :: any) :: Settings\n";
    return types;
}

} // namespace interface
