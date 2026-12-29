#pragma once

#include "script/approved_libraries.h"
#include "script/compiled_scripts.h"
#include "script/watchdog.h"

#include "logging/logging.h"
#include "lua.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Runs the game's Luau scripts: the kinds of the simulation, the generator of dungeons
// and the planner. They do the same on every machine, so they can keep nothing between
// calls: once a script has run, all its tables are read-only. An error in one stops the
// game, as it cannot do without what the script should do.
namespace script {

class Machine {
public:
    // The scripts can require any other of `scripts` as "@game/PATH", and `types`,
    // such as "@sim". Those have only types, so they are nil.
    Machine(const logging::Tag& tag, SharedCompiled scripts, std::vector<std::string> types);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;
    Machine(Machine&&) = delete;
    Machine& operator=(Machine&&) = delete;

    [[nodiscard]] lua_State* get_state() const {
        return state_;
    }

    [[nodiscard]] const Scripts& get_scripts() const {
        return scripts_->get_scripts();
    }

    // A script that runs for longer than this stops the program. It is ten seconds unless
    // this is called.
    void set_limit(double seconds) {
        watched_->set_limit(seconds);
    }

    // Runs a script, such as "dungeon/main", and pushes what it returns.
    void run(const std::string& path) const;

    // Calls the function under `count` arguments.
    void call(int count, int results) const;

    // Runs a thread of the state with `count` values from its stack, until it ends or
    // waits. Returns true if it ended.
    [[nodiscard]] bool resume(lua_State* thread, int count) const;

    // Logs the error and ends the program.
    [[noreturn]] void stop(std::string_view what) const;

private:
    static void stop_endless(lua_State* L, int gc);
    static int print(lua_State* L);
    static int require(lua_State* L);

    // Pushes the script as a function, or an error message.
    [[nodiscard]] bool load(lua_State* L, const std::string& path) const;

    const logging::Tag& tag_;
    SharedCompiled scripts_;
    std::vector<std::string> types_;
    lua_State* state_;
    ApprovedLibraries libraries_;
    // The results of the required scripts, by path.
    int modules_ref_ = LUA_NOREF;
    std::unique_ptr<Watched> watched_;
};

} // namespace script
