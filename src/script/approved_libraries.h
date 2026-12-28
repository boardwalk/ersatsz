#pragma once

#include "lua.h"

#include <cstdlib>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The parts of Luau's libraries for the scripts that must do the same on every machine.
// They have nothing else, so a new version of Luau cannot add anything unnoticed.
namespace script {

struct ApprovedLibrary {
    std::string_view name;
    lua_CFunction open;
    std::span<const std::string_view> members;
};
[[nodiscard]] std::span<const ApprovedLibrary> get_approved_libraries();

class ApprovedLibraries {
public:
    // Opens them in a new state. Call before luaL_sandbox.
    explicit ApprovedLibraries(lua_State* L);

    struct Bytecode {
        std::unique_ptr<char, decltype(&std::free)> bytes;
        std::size_t size = 0;
    };
    // Scripts must be compiled here. Otherwise the compiler turns calls such as
    // math.sin into instructions that never look at the library.
    [[nodiscard]] Bytecode make_bytecode(std::string_view source) const;

private:
    // Removes the fields of the table on top of the stack that are not among `names`.
    void remove_others(lua_State* L, std::span<const std::string_view> names,
                       std::string_view prefix);

    std::vector<std::string> disabled_builtins_;
};

} // namespace script
