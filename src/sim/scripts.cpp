#include "sim/scripts.h"

#include "logging/logging.h"
#include "lua.h"
#include "luacode.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <system_error>
#include <utility>

namespace sim {

namespace {

const logging::Tag kLog("sim.kinds");

// What a script prints: a line of the log, what it was given with tabs
// between.
int print(lua_State* L) {
    std::string line;
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        std::size_t size = 0;
        const char* text = luaL_tolstring(L, i, &size);
        line.append(i > 1 ? "\t" : "").append(text, size);
        lua_pop(L, 1);
    }
    logging::info(kLog, "{}", line);
    return 0;
}

constexpr int kPlaceTag = 1;

// The Lua state the scripts of one simulation run in, the turn that is
// being taken, and what has been reported of scripts that failed.
struct Vm {
    Vm() : state(luaL_newstate()) {}
    ~Vm() {
        lua_close(state);
    }
    Vm(const Vm&) = delete;
    Vm& operator=(const Vm&) = delete;
    Vm(Vm&&) = delete;
    Vm& operator=(Vm&&) = delete;

    void report(const std::string& what) {
        if (reported.insert(what).second) {
            logging::error(kLog, "{}", what);
        }
    }

    lua_State* state;
    Turn* turn = nullptr;
    int sim_ref = LUA_NOREF;
    std::set<std::string> reported;
};

Vm& vm_of(lua_State* L) {
    return *static_cast<Vm*>(lua_callbacks(L)->userdata);
}

// The turn being taken: a script called outside one has nothing to act on.
Turn& turn_of(lua_State* L) {
    Turn* turn = vm_of(L).turn;
    if (turn == nullptr) {
        luaL_error(L, "there is no turn being taken");
    }
    return *turn;
}

// A thing's handle is its id, as a pointer that points nowhere.
void push_thing(lua_State* L, ThingId id) {
    // NOLINTNEXTLINE(performance-no-int-to-ptr): the id is carried, not pointed at.
    lua_pushlightuserdata(L, reinterpret_cast<void*>(static_cast<std::uintptr_t>(id)));
}

ThingId thing_at(lua_State* L, int index) {
    luaL_checktype(L, index, LUA_TLIGHTUSERDATA);
    return static_cast<ThingId>(reinterpret_cast<std::uintptr_t>(lua_tolightuserdata(L, index)));
}

void push_value(lua_State* L, const Value& value) {
    if (const bool* truth = std::get_if<bool>(&value)) {
        lua_pushboolean(L, *truth ? 1 : 0);
    } else if (const double* number = std::get_if<double>(&value)) {
        lua_pushnumber(L, *number);
    } else if (const auto* text = std::get_if<std::string>(&value)) {
        lua_pushlstring(L, text->data(), text->size());
    } else if (const auto* metres = std::get_if<world::Vec3>(&value)) {
        lua_pushvector(L, metres->x, metres->y, metres->z);
    } else if (const Ref* thing = std::get_if<Ref>(&value)) {
        push_thing(L, thing->id);
    } else if (const auto* place = std::get_if<world::Position>(&value)) {
        void* made = lua_newuserdatatagged(L, sizeof(world::Position), kPlaceTag);
        new (made) world::Position(*place);
    } else {
        lua_pushnil(L);
    }
}

// What a script gave, as a value: an error if it is none of the things a
// thing may carry.
Value value_at(lua_State* L, int index) {
    switch (lua_type(L, index)) {
    case LUA_TNIL:
        return {};
    case LUA_TBOOLEAN:
        return lua_toboolean(L, index) != 0;
    case LUA_TNUMBER:
        return lua_tonumber(L, index);
    case LUA_TSTRING: {
        std::size_t size = 0;
        const char* text = lua_tolstring(L, index, &size);
        return std::string(text, size);
    }
    case LUA_TVECTOR: {
        const float* metres = lua_tovector(L, index);
        return world::Vec3(metres[0], metres[1], metres[2]); // NOLINT(*-pointer-arithmetic)
    }
    case LUA_TLIGHTUSERDATA:
        return Ref{.id = thing_at(L, index)};
    case LUA_TUSERDATA:
        if (const void* place = lua_touserdatatagged(L, index, kPlaceTag)) {
            return *static_cast<const world::Position*>(place);
        }
        break;
    default:
        break;
    }
    luaL_error(L, "a thing carries a truth, a number, text, a vector, a thing or a place");
}

// A table of values by name, as values: nothing for no table.
Values values_at(lua_State* L, int index) {
    Values values;
    if (lua_isnoneornil(L, index)) {
        return values;
    }
    luaL_checktype(L, index, LUA_TTABLE);
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            set_value(values, lua_tostring(L, -2), value_at(L, lua_gettop(L)));
        }
        lua_pop(L, 1);
    }
    return values;
}

// self:go(velocity)
int thing_go(lua_State* L) {
    Turn& turn = turn_of(L);
    if (thing_at(L, 1) != turn.self()) {
        luaL_error(L, "a thing moves only itself");
    }
    const float* metres = luaL_checkvector(L, 2);
    turn.go(world::Vec3(metres[0], metres[1], metres[2])); // NOLINT(*-pointer-arithmetic)
    return 0;
}

// thing.NAME
int thing_index(lua_State* L) {
    const Turn& turn = turn_of(L);
    const ThingId id = thing_at(L, 1);
    const std::string_view name = luaL_checkstring(L, 2);
    if (name == "go") {
        lua_pushcfunction(L, thing_go, "go");
        return 1;
    }
    if (name == "kind" || name == "velocity" || name == "owner") {
        const std::optional<Seen> seen = turn.seen(id);
        if (!seen || (name == "owner" && seen->owner == 0)) {
            lua_pushnil(L);
        } else if (name == "kind") {
            lua_pushlstring(L, seen->kind.data(), seen->kind.size());
        } else if (name == "owner") {
            push_thing(L, seen->owner);
        } else {
            lua_pushvector(L, seen->velocity.x, seen->velocity.y, seen->velocity.z);
        }
        return 1;
    }
    const Value* carried = turn.carried(id, name);
    push_value(L, carried != nullptr ? *carried : Value());
    return 1;
}

// thing.NAME = value
int thing_newindex(lua_State* L) {
    Turn& turn = turn_of(L);
    const ThingId id = thing_at(L, 1);
    const char* name = luaL_checkstring(L, 2);
    const std::string_view given = name;
    if (given == "go" || given == "kind" || given == "velocity" || given == "owner") {
        luaL_error(L, "a thing's %s is not something it carries", name);
    }
    turn.carry(id, given, value_at(L, 3));
    return 0;
}

int thing_tostring(lua_State* L) {
    const std::string digits = std::to_string(thing_at(L, 1));
    lua_pushlstring(L, digits.data(), digits.size());
    return 1;
}

// The thing whose turn it is, given as it must be.
void check_self(lua_State* L, const Turn& turn, int index) {
    if (thing_at(L, index) != turn.self()) {
        luaL_error(L, "a script acts for the thing whose turn it is");
    }
}

// Whose a thing is to be, as a script says it: a place for it to lie at,
// or the thing to hold it.
Where where_at(lua_State* L, int index) {
    if (lua_type(L, index) == LUA_TLIGHTUSERDATA) {
        return thing_at(L, index);
    }
    if (const void* given = lua_touserdatatagged(L, index, kPlaceTag)) {
        return *static_cast<const world::Position*>(given);
    }
    luaL_error(L, "a thing lies at a place, or is held by a thing");
}

// sim:near(self, metres)
int sim_near(lua_State* L) {
    const Turn& turn = turn_of(L);
    check_self(L, turn, 2);
    const std::vector<ThingId> near = turn.near(static_cast<float>(luaL_checknumber(L, 3)));
    lua_createtable(L, static_cast<int>(near.size()), 0);
    for (std::size_t i = 0; i < near.size(); ++i) {
        push_thing(L, near[i]);
        lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    return 1;
}

// sim:toward(self, other)
int sim_toward(lua_State* L) {
    const Turn& turn = turn_of(L);
    check_self(L, turn, 2);
    const world::Vec3 to = turn.toward(thing_at(L, 3));
    lua_pushvector(L, to.x, to.y, to.z);
    return 1;
}

// sim:held(by)
int sim_held(lua_State* L) {
    const std::vector<ThingId> held = turn_of(L).held(thing_at(L, 2));
    lua_createtable(L, static_cast<int>(held.size()), 0);
    for (std::size_t i = 0; i < held.size(); ++i) {
        push_thing(L, held[i]);
        lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    return 1;
}

// sim:messages(self)
int sim_messages(lua_State* L) {
    const Turn& turn = turn_of(L);
    check_self(L, turn, 2);
    const std::vector<Message>& messages = turn.messages();
    lua_createtable(L, static_cast<int>(messages.size()), 0);
    for (std::size_t i = 0; i < messages.size(); ++i) {
        const Message& message = messages[i];
        lua_createtable(L, 0, static_cast<int>(message.with.size()) + 2);
        for (const auto& [name, value] : message.with) {
            push_value(L, value);
            lua_setfield(L, -2, name.c_str());
        }
        lua_pushlstring(L, message.what.data(), message.what.size());
        lua_setfield(L, -2, "what");
        if (message.from != 0) {
            push_thing(L, message.from);
            lua_setfield(L, -2, "from");
        }
        lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    return 1;
}

// sim:send(to, what, with)
int sim_send(lua_State* L) {
    Turn& turn = turn_of(L);
    const ThingId to = thing_at(L, 2);
    std::string what = luaL_checkstring(L, 3);
    turn.send(to, std::move(what), values_at(L, 4));
    return 0;
}

// sim:world(what, with)
int sim_world(lua_State* L) {
    Turn& turn = turn_of(L);
    std::string what = luaL_checkstring(L, 2);
    turn.world(std::move(what), values_at(L, 3));
    return 0;
}

// sim:make(kind, where, carrying)
int sim_make(lua_State* L) {
    Turn& turn = turn_of(L);
    const std::string_view kind = luaL_checkstring(L, 2);
    const ThingId made = turn.make(kind, where_at(L, 3), values_at(L, 4));
    if (made == 0) {
        lua_pushnil(L);
    } else {
        push_thing(L, made);
    }
    return 1;
}

// sim:give(thing, where)
int sim_give(lua_State* L) {
    turn_of(L).give(thing_at(L, 2), where_at(L, 3));
    return 0;
}

// sim:destroy(thing)
int sim_destroy(lua_State* L) {
    turn_of(L).destroy(thing_at(L, 2));
    return 0;
}

// A kind whose rule is a script's step function.
class Scripted final : public Kind {
public:
    Scripted(std::shared_ptr<Vm> vm, int step) : vm_(std::move(vm)), step_(step) {}

    void step(Turn& turn) const override {
        lua_State* L = vm_->state;
        vm_->turn = &turn;
        lua_getref(L, step_);
        push_thing(L, turn.self());
        lua_getref(L, vm_->sim_ref);
        if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
            const char* said = lua_tostring(L, -1);
            vm_->report(said != nullptr ? said : "failed, and did not say how");
            lua_pop(L, 1);
        }
        vm_->turn = nullptr;
    }

private:
    std::shared_ptr<Vm> vm_;
    int step_;
};

// What the scripts are given of Luau: its libraries, without what reaches
// outside or differs from run to run; the handles' ways; and the
// simulation.
void open(Vm& vm) {
    lua_State* L = vm.state;
    lua_callbacks(L)->userdata = &vm;
    luaL_openlibs(L);
    lua_pushcfunction(L, print, "print");
    lua_setglobal(L, "print");
    for (const char* gone : {"os", "debug"}) {
        lua_pushnil(L);
        lua_setglobal(L, gone);
    }
    lua_getglobal(L, "math");
    for (const char* gone : {"random", "randomseed"}) {
        lua_pushnil(L);
        lua_setfield(L, -2, gone);
    }
    lua_pop(L, 1);
    // Every thing's handle is of the one kind of value, and they share
    // what is done with them.
    lua_pushlightuserdata(L, nullptr);
    lua_createtable(L, 0, 3);
    lua_pushcfunction(L, thing_index, "index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, thing_newindex, "newindex");
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, thing_tostring, "tostring");
    lua_setfield(L, -2, "__tostring");
    lua_setmetatable(L, -2);
    lua_pop(L, 1);
    lua_createtable(L, 0, 8);
    const auto functions = std::to_array<std::pair<const char*, lua_CFunction>>({
        {"near", sim_near},
        {"toward", sim_toward},
        {"held", sim_held},
        {"messages", sim_messages},
        {"send", sim_send},
        {"world", sim_world},
        {"make", sim_make},
        {"give", sim_give},
        {"destroy", sim_destroy},
    });
    for (const auto& [name, function] : functions) {
        lua_pushcfunction(L, function, name);
        lua_setfield(L, -2, name);
    }
    lua_setreadonly(L, -1, 1);
    vm.sim_ref = lua_ref(L, -1);
    lua_pop(L, 1);
    luaL_sandbox(L);
}

// Runs a script, and gives back the step function of the table it gives:
// nothing, having said why, if it does not.
std::optional<int> step_of(Vm& vm, const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const std::string name = "=" + file.filename().string();
    lua_State* L = vm.state;
    std::size_t size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), nullptr, &size);
    const int loaded = luau_load(L, name.c_str(), bytecode, size, 0);
    std::free(bytecode); // NOLINT(*-no-malloc, *-owning-memory): Luau's to free so.
    if (loaded != 0 || lua_pcall(L, 0, 1, 0) != LUA_OK) {
        const char* said = lua_tostring(L, -1);
        vm.report(said != nullptr ? said : file.string() + " could not be run");
        lua_pop(L, 1);
        return std::nullopt;
    }
    if (!lua_istable(L, -1)) {
        vm.report(file.filename().string() + " gives back no table");
        lua_pop(L, 1);
        return std::nullopt;
    }
    lua_getfield(L, -1, "step");
    if (!lua_isfunction(L, -1)) {
        vm.report(file.filename().string() + " has no step function");
        lua_pop(L, 2);
        return std::nullopt;
    }
    const int step = lua_ref(L, -1);
    lua_pop(L, 2);
    return step;
}

} // namespace

Kinds scripted_kinds(const std::filesystem::path& folder) {
    Kinds kinds;
    std::error_code error;
    std::vector<std::filesystem::path> files;
    for (std::filesystem::directory_iterator file(folder, error);
         !error && file != std::filesystem::directory_iterator(); file.increment(error)) {
        if (file->path().extension() == ".luau") {
            files.push_back(file->path());
        }
    }
    if (files.empty()) {
        logging::warn(kLog,
                      "there are no kinds of thing in {}: nothing in the world will have a rule",
                      folder.string());
        return kinds;
    }
    std::ranges::sort(files);
    const std::shared_ptr<Vm> vm = std::make_shared<Vm>();
    open(*vm);
    for (const std::filesystem::path& file : files) {
        if (const std::optional<int> step = step_of(*vm, file)) {
            kinds.emplace(file.stem().string(), std::make_unique<Scripted>(vm, *step));
        }
    }
    return kinds;
}

} // namespace sim
