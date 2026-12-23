#include "interface/settings_script.h"

#include "settings/settings.h"

#include "lua.h"
#include "lualib.h"

#include <array>
#include <cstring>
#include <optional>
#include <string>
#include <utility>

namespace interface {

namespace {

void push_given(lua_State* L, const settings::Value& given) {
    if (const double* number = std::get_if<double>(&given.content)) {
        lua_pushnumber(L, *number);
    } else if (const bool* truth = std::get_if<bool>(&given.content)) {
        lua_pushboolean(L, *truth ? 1 : 0);
    } else if (const std::string* text = std::get_if<std::string>(&given.content)) {
        lua_pushlstring(L, text->data(), text->size());
    } else {
        lua_pushnil(L);
    }
}

const char* kind_name(settings::Description::Kind kind) {
    switch (kind) {
    case settings::Description::Kind::Number:
        return "number";
    case settings::Description::Kind::Boolean:
        return "truth";
    case settings::Description::Kind::Choice:
        return "choice";
    case settings::Description::Kind::Texts:
        break;
    }
    return "number";
}

void push_setting(lua_State* L, const settings::Setting& setting) {
    lua_createtable(L, 0, 9);
    lua_pushstring(L, setting.get_key());
    lua_setfield(L, -2, "key");
    lua_pushstring(L, setting.get_help());
    lua_setfield(L, -2, "help");
    const settings::Description description = setting.describe();
    lua_pushstring(L, kind_name(description.kind));
    lua_setfield(L, -2, "kind");
    push_given(L, setting.get_current());
    lua_setfield(L, -2, "value");
    push_given(L, setting.get_default());
    lua_setfield(L, -2, "default");
    lua_pushboolean(L, setting.get_reload() == settings::Reload::AtStart ? 1 : 0);
    lua_setfield(L, -2, "at_start");
    if (description.kind == settings::Description::Kind::Number) {
        lua_pushnumber(L, static_cast<double>(description.min));
        lua_setfield(L, -2, "min");
        lua_pushnumber(L, static_cast<double>(description.max));
        lua_setfield(L, -2, "max");
    } else if (description.kind == settings::Description::Kind::Choice) {
        lua_createtable(L, static_cast<int>(description.names.size()), 0);
        for (std::size_t i = 0; i < description.names.size(); ++i) {
            lua_pushstring(L, description.names[i].c_str());
            lua_rawseti(L, -2, static_cast<int>(i) + 1);
        }
        lua_setfield(L, -2, "names");
    }
}

// settings.list()
int list(lua_State* L) {
    const auto sections = settings::collect_settings();
    lua_createtable(L, static_cast<int>(sections.size()), 0);
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const auto& [section, members] = sections[i];
        lua_createtable(L, 0, 3);
        lua_pushstring(L, section->get_name());
        lua_setfield(L, -2, "name");
        lua_pushstring(L, section->get_help());
        lua_setfield(L, -2, "help");
        lua_createtable(L, static_cast<int>(members.size()), 0);
        for (std::size_t j = 0; j < members.size(); ++j) {
            push_setting(L, *members[j]);
            lua_rawseti(L, -2, static_cast<int>(j) + 1);
        }
        lua_setfield(L, -2, "settings");
        lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    return 1;
}

// settings.set(section, key, value, keep)
int set(lua_State* L) {
    const char* section_name = luaL_checkstring(L, 1);
    const char* key = luaL_checkstring(L, 2);
    settings::Value given;
    switch (lua_type(L, 3)) {
    case LUA_TNUMBER:
        given.content = lua_tonumber(L, 3);
        break;
    case LUA_TBOOLEAN:
        given.content = lua_toboolean(L, 3) != 0;
        break;
    case LUA_TSTRING:
        given.content = std::string(lua_tostring(L, 3));
        break;
    default:
        given.content = settings::Value::Other{luaL_typename(L, 3)};
        break;
    }
    const bool keep = lua_toboolean(L, 4) != 0;
    for (const auto& [section, members] : settings::collect_settings()) {
        if (std::strcmp(section->get_name(), section_name) != 0) {
            continue;
        }
        for (const settings::Setting* setting : members) {
            if (std::strcmp(setting->get_key(), key) == 0) {
                const std::optional<std::string> why = settings::set(*setting, given, keep);
                lua_pushboolean(L, why ? 0 : 1);
                if (why) {
                    lua_pushstring(L, why->c_str());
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

// settings.changes()
int changes(lua_State* L) {
    lua_pushnumber(L, static_cast<double>(settings::count_changes()));
    return 1;
}

// A function given to the scripts, and its type, as Luau writes it.
struct Function {
    const char* name;
    lua_CFunction function;
    const char* type;
};
constexpr std::array<Function, 3> kFunctions = {
    Function{.name = "list", .function = list, .type = "() -> { Section }"},
    Function{
        .name = "set",
        .function = set,
        .type = "(section: string, key: string, value: number | boolean | string, keep: "
                "boolean?) -> (boolean, string?)",
    },
    Function{.name = "changes", .function = changes, .type = "() -> number"},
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

std::string settings_types() {
    std::string types = R"(--!strict
-- What require("@settings") gives the interface's scripts, for the type
-- checker and for editors. Written by `ersatsz-luaucheck --write` from
-- src/interface/settings_script.cpp: change it there.

-- A setting, by its kind.
export type NumberSetting = {
    kind: "number",
    key: string,
    help: string,
    at_start: boolean,
    value: number,
    default: number,
    min: number,
    max: number,
}
export type TruthSetting = {
    kind: "truth",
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
export type Setting = NumberSetting | TruthSetting | ChoiceSetting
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
