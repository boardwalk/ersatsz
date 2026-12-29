#include "script/machine.h"

#include "lualib.h"
#include "script/kept_state.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace script {

namespace {

// Runs where the error happened, and adds the calls that led to it.
int add_trace(lua_State* L) {
    luaL_traceback(L, L, luaL_tolstring(L, 1, nullptr), 1);
    return 1;
}

const Machine& get_machine(lua_State* L) {
    return *static_cast<const Machine*>(lua_tolightuserdata(L, lua_upvalueindex(1)));
}

} // namespace

Machine::Machine(const logging::Tag& tag, SharedCompiled scripts, std::vector<std::string> types)
    : tag_(tag), scripts_(std::move(scripts)), types_(std::move(types)), state_(luaL_newstate()),
      libraries_(state_) {
    lua_State* L = state_;
    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, print, "print", 1);
    lua_setglobal(L, "print");
    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, require, "require", 1);
    lua_setglobal(L, "require");
    lua_newtable(L);
    modules_ref_ = lua_ref(L, -1);
    lua_pop(L, 1);
    luaL_sandbox(L);
    lua_callbacks(L)->userdata = this;
    watched_ = std::make_unique<Watched>(L, stop_endless);
}

Machine::~Machine() {
    watched_.reset();
    lua_close(state_);
}

void Machine::run(const std::string& path) const {
    if (!load(state_, path)) {
        const char* message = lua_tostring(state_, -1);
        stop(message != nullptr ? message : "no message");
    }
    call(0, 1);
    freeze(state_);
}

void Machine::call(int count, int results) const {
    lua_State* L = state_;
    const int handler = lua_gettop(L) - count;
    lua_pushcfunction(L, add_trace, "add_trace");
    lua_insert(L, handler);
    const Watched::Run run(*watched_);
    if (lua_pcall(L, count, results, handler) != LUA_OK) {
        const char* message = lua_tostring(L, -1);
        stop(message != nullptr ? message : "no message");
    }
    lua_remove(L, handler);
}

bool Machine::resume(lua_State* thread, int count) const {
    const Watched::Run run(*watched_);
    const int status = lua_resume(thread, nullptr, count);
    if (status != LUA_OK && status != LUA_YIELD) {
        luaL_traceback(state_, thread, luaL_tolstring(thread, -1, nullptr), 0);
        stop(lua_tostring(state_, -1));
    }
    return status == LUA_OK;
}

void Machine::stop(std::string_view what) const {
    logging::log_error(tag_, "a script failed: {}", what);
    std::abort();
}

// Luau calls this at the next loop or call. During garbage collection (gc >= 0), nothing may
// be done.
void Machine::stop_endless(lua_State* L, int gc) {
    if (gc >= 0) {
        return;
    }
    const Machine& machine = *static_cast<const Machine*>(lua_callbacks(L)->userdata);
    lua_checkstack(L, LUA_MINSTACK);
    luaL_traceback(L, L, "it ran for too long", 0);
    machine.stop(lua_tostring(L, -1));
}

int Machine::print(lua_State* L) {
    std::string line;
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        std::size_t size = 0;
        const char* text = luaL_tolstring(L, i, &size);
        line.append(i > 1 ? "\t" : "").append(text, size);
        lua_pop(L, 1);
    }
    logging::log_info(get_machine(L).tag_, "{}", line);
    return 0;
}

bool Machine::load(lua_State* L, const std::string& path) const {
    const CompiledScripts::Result* compiled = scripts_->find(path, libraries_);
    if (compiled == nullptr) {
        lua_pushfstring(L, "there is no script %s", path.c_str());
        return false;
    }
    if (!compiled->error.empty()) {
        lua_pushlstring(L, compiled->error.data(), compiled->error.size());
        return false;
    }
    const std::string chunk_name = "=" + get_file_name(path);
    return luau_load(L, chunk_name.c_str(), compiled->bytecode.data(), compiled->bytecode.size(),
                     0) == 0;
}

// Runs each script once.
int Machine::require(lua_State* L) {
    const Machine& machine = get_machine(L);
    const std::string_view path = luaL_checkstring(L, 1);
    if (std::ranges::find(machine.types_, path) != machine.types_.end()) {
        lua_pushnil(L);
        return 1;
    }
    constexpr std::string_view kGame = "@game/";
    const std::string script(path.substr(std::min(path.size(), kGame.size())));
    const bool is_plain = !script.empty() && std::ranges::all_of(script, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '/';
    });
    if (!path.starts_with(kGame) || !is_plain) {
        luaL_error(L, "require: \"%s\" must be %s, or @game/PATH for another script",
                   std::string(path).c_str(), machine.types_.front().c_str());
    }
    lua_getref(L, machine.modules_ref_);
    lua_getfield(L, -1, script.c_str());
    if (!lua_isnil(L, -1)) {
        return 1;
    }
    lua_pop(L, 1);
    if (!machine.load(L, script)) {
        lua_error(L);
    }
    lua_call(L, 0, 1);
    freeze(L);
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, script.c_str());
    return 1;
}

} // namespace script
