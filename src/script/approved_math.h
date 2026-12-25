#pragma once

#include "lua.h"

#include <cstdlib>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Numbers in the simulation must be the same on every machine, but sin, exp,
// pow and others of the C library differ in the last bit.
namespace script {

// Whatever else a library has is removed.
struct ApprovedLibrary {
    std::string_view name;
    std::span<const std::string_view> members;
};
[[nodiscard]] std::span<const ApprovedLibrary> get_approved_libraries();

class ApprovedMath {
public:
    // Call after luaL_openlibs and before luaL_sandbox.
    explicit ApprovedMath(lua_State* L);

    struct Bytecode {
        std::unique_ptr<char, decltype(&std::free)> bytes;
        std::size_t size = 0;
    };
    // Scripts must be compiled here. Otherwise the compiler turns calls such as
    // math.sin into instructions that never look at the library.
    [[nodiscard]] Bytecode make_bytecode(std::string_view source) const;

private:
    std::vector<std::string> disabled_builtins_;
};

} // namespace script
