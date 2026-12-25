#pragma once

#include "script/approved_math.h"

#include "logging/logging.h"
#include "lua.h"

#include <filesystem>
#include <string>
#include <string_view>

// Runs Luau scripts that must do the same on every machine: the kinds of the
// simulation, and the generator of dungeons. They are part of the game, so an
// error in one stops it, as it cannot do without what the script should do.
namespace script {

class Machine {
public:
    // Scripts can require others in the folder as "./NAME" or "./shared/NAME",
    // and `types`, such as "@sim". That has only types, so it is nil.
    Machine(const logging::Tag& tag, std::filesystem::path folder, std::string types);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;
    Machine(Machine&&) = delete;
    Machine& operator=(Machine&&) = delete;

    [[nodiscard]] lua_State* get_state() const {
        return state_;
    }

    // Runs a script of the folder, and pushes what it returns.
    void run(const std::string& name) const;

    // Calls the function under `count` arguments.
    void call(int count, int results) const;

    // Logs the error and ends the program.
    [[noreturn]] void stop(std::string_view what) const;

private:
    static int print(lua_State* L);
    static int require(lua_State* L);

    // Pushes the script as a function, or an error message.
    [[nodiscard]] bool load(lua_State* L, const std::string& name) const;

    const logging::Tag& tag_;
    std::filesystem::path folder_;
    std::string types_;
    lua_State* state_;
    ApprovedMath math_;
    // The results of the required scripts, by name.
    int modules_ref_ = LUA_NOREF;
};

} // namespace script
