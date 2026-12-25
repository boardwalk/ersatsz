#include "script/approved_math.h"

#include "luacode.h"
#include "lualib.h"

#include <Jolt/Jolt.h>

#include <Jolt/Math/Trigonometry.h>
#include <algorithm>
#include <array>
#include <format>

namespace script {

namespace {

// The standard fixes the results of arithmetic and sqrt, and these use nothing
// else. checks/script covers them.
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
constexpr std::array<ApprovedLibrary, 2> kLibraries = {
    ApprovedLibrary{.name = "math", .members = kMathNames},
    ApprovedLibrary{.name = "vector", .members = kVectorNames},
};

// Jolt's functions are the same everywhere. They work in 32-bit floats.
template <float (*kFunction)(float)> int call_with_one(lua_State* L) {
    lua_pushnumber(L, static_cast<double>(kFunction(static_cast<float>(luaL_checknumber(L, 1)))));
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
    Replacement{.name = "cos", .function = call_with_one<JPH::Cos>},
    Replacement{.name = "sin", .function = call_with_one<JPH::Sin>},
    Replacement{.name = "tan", .function = call_with_one<JPH::Tan>},
};

} // namespace

std::span<const ApprovedLibrary> get_approved_libraries() {
    return kLibraries;
}

ApprovedMath::ApprovedMath(lua_State* L) {
    for (const ApprovedLibrary& library : kLibraries) {
        const std::string library_name(library.name);
        lua_getglobal(L, library_name.c_str());
        std::vector<std::string> removed;
        lua_pushnil(L);
        while (lua_next(L, -2) != 0) {
            lua_pop(L, 1);
            const std::string name = lua_tostring(L, -1);
            if (std::ranges::find(library.members, name) == library.members.end()) {
                removed.push_back(name);
            }
        }
        for (const std::string& name : removed) {
            lua_pushnil(L);
            lua_setfield(L, -2, name.c_str());
            disabled_builtins_.push_back(std::format("{}.{}", library.name, name));
        }
        lua_pop(L, 1);
    }
    lua_getglobal(L, "math");
    for (const Replacement& replacement : kReplacements) {
        lua_pushcfunction(L, replacement.function, replacement.name);
        lua_setfield(L, -2, replacement.name);
        disabled_builtins_.push_back(std::format("math.{}", replacement.name));
    }
    lua_pop(L, 1);
}

ApprovedMath::Bytecode ApprovedMath::make_bytecode(std::string_view source) const {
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
