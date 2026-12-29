#include "script/approved_libraries.h"

#include "luacode.h"
#include "lualib.h"

#include <Jolt/Jolt.h>

#include <Jolt/Math/Trigonometry.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <utility>

namespace script {

namespace {

// Left out are those with which a script could keep something between calls, such as
// setfenv, or call our functions on the wrong value, such as getmetatable.
constexpr std::array<std::string_view, 16> kFunctionNames = {
    "assert", "error",  "ipairs", "next",         "pairs",    "pcall",    "rawequal", "rawget",
    "rawlen", "rawset", "select", "setmetatable", "tonumber", "tostring", "type",     "typeof",
};
constexpr std::array<std::string_view, 13> kTableNames = {
    "clear",    "clone", "concat", "create", "find", "freeze", "insert",
    "isfrozen", "move",  "pack",   "remove", "sort", "unpack",
};
constexpr std::array<std::string_view, 17> kStringNames = {
    "byte", "char",     "find", "format",  "gmatch", "gsub", "len",    "lower", "match",
    "pack", "packsize", "rep",  "reverse", "split",  "sub",  "unpack", "upper",
};
constexpr std::array<std::string_view, 15> kBitNames = {
    "arshift", "band",    "bnot",    "bor",    "btest",   "bxor",    "byteswap", "countlz",
    "countrz", "extract", "lrotate", "lshift", "replace", "rrotate", "rshift",
};
// Without those of the C library that differ in the last bit, such as exp and pow. The
// standard fixes the results of arithmetic and sqrt, and these use nothing else.
constexpr std::array<std::string_view, 34> kMathNames = {
    "abs",   "acos",  "asin", "atan",  "atan2", "ceil",     "clamp", "cos",   "deg",
    "e",     "floor", "fmod", "frexp", "huge",  "isfinite", "isinf", "isnan", "ldexp",
    "lerp",  "map",   "max",  "min",   "modf",  "nan",      "phi",   "pi",    "rad",
    "round", "sign",  "sin",  "sqrt",  "sqrt2", "tan",      "tau",
};
constexpr std::array<std::string_view, 15> kVectorNames = {
    "abs",       "ceil", "clamp", "create",    "cross", "dot",  "floor", "lerp",
    "magnitude", "max",  "min",   "normalize", "one",   "sign", "zero",
};
constexpr std::array<ApprovedLibrary, 5> kLibraries = {
    ApprovedLibrary{.name = LUA_TABLIBNAME, .open = luaopen_table, .members = kTableNames},
    ApprovedLibrary{.name = LUA_STRLIBNAME, .open = luaopen_string, .members = kStringNames},
    ApprovedLibrary{.name = LUA_BITLIBNAME, .open = luaopen_bit32, .members = kBitNames},
    ApprovedLibrary{.name = LUA_MATHLIBNAME, .open = luaopen_math, .members = kMathNames},
    ApprovedLibrary{.name = LUA_VECLIBNAME, .open = luaopen_vector, .members = kVectorNames},
};

void open_library(lua_State* L, lua_CFunction open, std::string_view name) {
    lua_pushcfunction(L, open, "open");
    lua_pushlstring(L, name.data(), name.size());
    lua_call(L, 1, 0);
}

// Jolt's functions are the same everywhere. They work in 32-bit floats.
template <float (*kFunction)(float)> int call_with_one(lua_State* L) {
    lua_pushnumber(L, static_cast<double>(kFunction(static_cast<float>(luaL_checknumber(L, 1)))));
    return 1;
}

// The same for an angle in radians. A large one would lose its precision in 32 bits, and a
// huge one gives results that differ between processors, so it is brought within one turn.
template <float (*kFunction)(float)> int call_with_angle(lua_State* L) {
    const double angle = luaL_checknumber(L, 1);
    if (!std::isfinite(angle)) {
        luaL_error(L, "an angle is not finite");
    }
    const double within_turn = std::fmod(angle, 2.0 * std::numbers::pi);
    lua_pushnumber(L, static_cast<double>(kFunction(static_cast<float>(within_turn))));
    return 1;
}

int call_atan2(lua_State* L) {
    const auto y = static_cast<float>(luaL_checknumber(L, 1));
    const auto x = static_cast<float>(luaL_checknumber(L, 2));
    lua_pushnumber(L, static_cast<double>(JPH::ATan2(y, x)));
    return 1;
}

struct Replacement {
    const char* name;
    lua_CFunction function;
};
constexpr std::array<Replacement, 7> kReplacements = {
    Replacement{.name = "acos", .function = call_with_one<JPH::ACos>},
    Replacement{.name = "asin", .function = call_with_one<JPH::ASin>},
    Replacement{.name = "atan", .function = call_with_one<JPH::ATan>},
    Replacement{.name = "atan2", .function = call_atan2},
    Replacement{.name = "cos", .function = call_with_angle<JPH::Cos>},
    Replacement{.name = "sin", .function = call_with_angle<JPH::Sin>},
    Replacement{.name = "tan", .function = call_with_angle<JPH::Tan>},
};

} // namespace

std::span<const ApprovedLibrary> get_approved_libraries() {
    return kLibraries;
}

ApprovedLibraries::ApprovedLibraries(lua_State* L) {
    open_library(L, luaopen_base, "");
    std::vector<std::string_view> globals(kFunctionNames.begin(), kFunctionNames.end());
    for (const ApprovedLibrary& library : kLibraries) {
        const std::string name(library.name);
        open_library(L, library.open, name);
        lua_getglobal(L, name.c_str());
        remove_others(L, library.members, name + ".");
        lua_pop(L, 1);
        globals.push_back(library.name);
    }
    // Last, because libraries add globals too, such as `unpack`.
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    remove_others(L, globals, "");
    lua_pop(L, 1);
    lua_getglobal(L, "math");
    for (const Replacement& replacement : kReplacements) {
        lua_pushcfunction(L, replacement.function, replacement.name);
        lua_setfield(L, -2, replacement.name);
        disabled_builtins_.push_back(std::format("math.{}", replacement.name));
    }
    lua_pop(L, 1);
}

void ApprovedLibraries::remove_others(lua_State* L, std::span<const std::string_view> names,
                                      std::string_view prefix) {
    std::vector<std::string> removed;
    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        lua_pop(L, 1);
        std::string name = lua_tostring(L, -1);
        if (std::ranges::find(names, name) == names.end()) {
            removed.push_back(std::move(name));
        }
    }
    for (const std::string& name : removed) {
        lua_pushnil(L);
        lua_setfield(L, -2, name.c_str());
        disabled_builtins_.push_back(std::format("{}{}", prefix, name));
    }
}

ApprovedLibraries::Bytecode ApprovedLibraries::make_bytecode(std::string_view source) const {
    std::vector<const char*> disabled;
    disabled.reserve(disabled_builtins_.size() + 1);
    for (const std::string& name : disabled_builtins_) {
        disabled.push_back(name.c_str());
    }
    disabled.push_back(nullptr);
    lua_CompileOptions options{};
    options.optimizationLevel = 1;
    options.debugLevel = 1;
    options.disabledBuiltins = disabled.data();
    std::size_t size = 0;
    char* bytes = luau_compile(source.data(), source.size(), &options, &size);
    return {.bytes = {bytes, &std::free}, .size = size};
}

} // namespace script
