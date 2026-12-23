#include "sim/scripts.h"

#include "files/files.h"
#include "logging/logging.h"
#include "lua.h"
#include "luacode.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <iterator>
#include <optional>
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

// An object's handle is its id, as a pointer that points nowhere.
void push_object(lua_State* L, ObjectId id) {
    // NOLINTNEXTLINE(performance-no-int-to-ptr): the id is carried, not pointed at.
    lua_pushlightuserdata(L, reinterpret_cast<void*>(static_cast<std::uintptr_t>(id)));
}

ObjectId object_at(lua_State* L, int index) {
    luaL_checktype(L, index, LUA_TLIGHTUSERDATA);
    return static_cast<ObjectId>(reinterpret_cast<std::uintptr_t>(lua_tolightuserdata(L, index)));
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
    } else if (const Ref* object = std::get_if<Ref>(&value)) {
        push_object(L, object->id);
    } else if (const auto* place = std::get_if<world::Position>(&value)) {
        void* made = lua_newuserdatatagged(L, sizeof(world::Position), kPlaceTag);
        new (made) world::Position(*place);
    } else {
        lua_pushnil(L);
    }
}

// What a script gave, as a value: an error if it is none of the things an
// object may carry.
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
        return Ref{.id = object_at(L, index)};
    case LUA_TUSERDATA:
        if (const void* place = lua_touserdatatagged(L, index, kPlaceTag)) {
            return *static_cast<const world::Position*>(place);
        }
        break;
    default:
        break;
    }
    luaL_error(L, "an object carries a truth, a number, text, a vector, an object or a place");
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
int object_go(lua_State* L) {
    Turn& turn = turn_of(L);
    if (object_at(L, 1) != turn.self()) {
        luaL_error(L, "an object moves only itself");
    }
    const float* metres = luaL_checkvector(L, 2);
    turn.go(world::Vec3(metres[0], metres[1], metres[2])); // NOLINT(*-pointer-arithmetic)
    return 0;
}

// object.NAME
int object_index(lua_State* L) {
    const Turn& turn = turn_of(L);
    const ObjectId id = object_at(L, 1);
    const std::string_view name = luaL_checkstring(L, 2);
    if (name == "go") {
        lua_pushcfunction(L, object_go, "go");
        return 1;
    }
    if (name == "kind" || name == "velocity" || name == "owner") {
        const std::optional<Seen> seen = turn.seen(id);
        if (!seen || (name == "owner" && seen->owner == 0)) {
            lua_pushnil(L);
        } else if (name == "kind") {
            lua_pushlstring(L, seen->kind.data(), seen->kind.size());
        } else if (name == "owner") {
            push_object(L, seen->owner);
        } else {
            lua_pushvector(L, seen->velocity.x, seen->velocity.y, seen->velocity.z);
        }
        return 1;
    }
    const Value* carried = turn.carried(id, name);
    push_value(L, carried != nullptr ? *carried : Value());
    return 1;
}

// object.NAME = value
int object_newindex(lua_State* L) {
    Turn& turn = turn_of(L);
    const ObjectId id = object_at(L, 1);
    const char* name = luaL_checkstring(L, 2);
    const std::string_view given = name;
    if (given == "go" || given == "kind" || given == "velocity" || given == "owner") {
        luaL_error(L, "an object's %s is not something it carries", name);
    }
    turn.carry(id, given, value_at(L, 3));
    return 0;
}

int object_tostring(lua_State* L) {
    const std::string digits = std::to_string(object_at(L, 1));
    lua_pushlstring(L, digits.data(), digits.size());
    return 1;
}

// The object whose turn it is, given as it must be.
void check_self(lua_State* L, const Turn& turn, int index) {
    if (object_at(L, index) != turn.self()) {
        luaL_error(L, "a script acts for the object whose turn it is");
    }
}

// Whose an object is to be, as a script says it: a place for it to lie at,
// or the object to hold it.
Where where_at(lua_State* L, int index) {
    if (lua_type(L, index) == LUA_TLIGHTUSERDATA) {
        return object_at(L, index);
    }
    if (const void* given = lua_touserdatatagged(L, index, kPlaceTag)) {
        return *static_cast<const world::Position*>(given);
    }
    luaL_error(L, "an object lies at a place, or is held by an object");
}

// sim:near(self, metres)
int sim_near(lua_State* L) {
    const Turn& turn = turn_of(L);
    check_self(L, turn, 2);
    const std::vector<ObjectId> near = turn.near(static_cast<float>(luaL_checknumber(L, 3)));
    lua_createtable(L, static_cast<int>(near.size()), 0);
    for (std::size_t i = 0; i < near.size(); ++i) {
        push_object(L, near[i]);
        lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    return 1;
}

// sim:toward(self, other)
int sim_toward(lua_State* L) {
    const Turn& turn = turn_of(L);
    check_self(L, turn, 2);
    const world::Vec3 to = turn.toward(object_at(L, 3));
    lua_pushvector(L, to.x, to.y, to.z);
    return 1;
}

// sim:held(by)
int sim_held(lua_State* L) {
    const std::vector<ObjectId> held = turn_of(L).held(object_at(L, 2));
    lua_createtable(L, static_cast<int>(held.size()), 0);
    for (std::size_t i = 0; i < held.size(); ++i) {
        push_object(L, held[i]);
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
            push_object(L, message.from);
            lua_setfield(L, -2, "from");
        }
        lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    return 1;
}

// sim:send(to, what, with)
int sim_send(lua_State* L) {
    Turn& turn = turn_of(L);
    const ObjectId to = object_at(L, 2);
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
    const ObjectId made = turn.make(kind, where_at(L, 3), values_at(L, 4));
    if (made == 0) {
        lua_pushnil(L);
    } else {
        push_object(L, made);
    }
    return 1;
}

// sim:give(object, where)
int sim_give(lua_State* L) {
    turn_of(L).give(object_at(L, 2), where_at(L, 3));
    return 0;
}

// sim:destroy(object)
int sim_destroy(lua_State* L) {
    turn_of(L).destroy(object_at(L, 2));
    return 0;
}

// The functions a script gives, each held in its Lua state, or none.
struct Functions {
    std::optional<int> step;
    std::optional<int> used;
};

// A kind whose rules are a script's functions.
class Scripted final : public Kind {
public:
    Scripted(std::shared_ptr<Vm> vm, Functions functions)
        : vm_(std::move(vm)), functions_(functions) {}

    void step(Turn& turn) const override {
        if (functions_.step) {
            call(turn, *functions_.step, {});
        }
    }

    [[nodiscard]] bool usable() const override {
        return functions_.used.has_value();
    }

    void used(Turn& turn, ObjectId who, ObjectId with) const override {
        if (functions_.used) {
            call(turn, *functions_.used, {who, with});
        }
    }

private:
    // Calls one of the script's functions, with the object whose turn it
    // is, the simulation, and some objects more: nil for nought.
    void call(Turn& turn, int function, std::initializer_list<ObjectId> more) const {
        lua_State* L = vm_->state;
        vm_->turn = &turn;
        lua_getref(L, function);
        push_object(L, turn.self());
        lua_getref(L, vm_->sim_ref);
        for (const ObjectId each : more) {
            if (each != 0) {
                push_object(L, each);
            } else {
                lua_pushnil(L);
            }
        }
        if (lua_pcall(L, 2 + static_cast<int>(more.size()), 0, 0) != LUA_OK) {
            const char* said = lua_tostring(L, -1);
            vm_->report(said != nullptr ? said : "failed, and did not say how");
            lua_pop(L, 1);
        }
        vm_->turn = nullptr;
    }

    std::shared_ptr<Vm> vm_;
    Functions functions_;
};

// A function of the simulation's that the scripts are given, its type as
// Luau writes it, and what it does.
struct Function {
    const char* name;
    lua_CFunction function;
    const char* type;
    std::string_view about;
};
constexpr std::array<Function, 9> kFunctions = {
    Function{
        .name = "near",
        .function = sim_near,
        .type = "(self: Sim, me: Handle, metres: number) -> { Object }",
        .about = "The live objects within so far of this one that lie, and the characters,\n"
                 "lowest id first, and not itself. For a partition, all that lie in it.",
    },
    Function{
        .name = "toward",
        .function = sim_toward,
        .type = "(self: Sim, me: Handle, other: Handle) -> vector",
        .about = "How far the other is from this one, each way, in metres.",
    },
    Function{
        .name = "held",
        .function = sim_held,
        .type = "(self: Sim, by: Handle) -> { Object }",
        .about = "What an object or a character holds, lowest id first.",
    },
    Function{
        .name = "messages",
        .function = sim_messages,
        .type = "(self: Sim, me: Handle) -> { Message }",
        .about = "What has been said to this one since its last turn.",
    },
    Function{
        .name = "send",
        .function = sim_send,
        .type = "(self: Sim, to: Handle, what: string, with: Values?) -> ()",
        .about = "Says something to another object, which hears it in its next turn. It\n"
                 "may go unheard.",
    },
    Function{
        .name = "world",
        .function = sim_world,
        .type = "(self: Sim, what: string, with: Values?) -> ()",
        .about = "Says something to the world, which is whoever runs the simulation: it\n"
                 "hears it as the tick ends.",
    },
    Function{
        .name = "make",
        .function = sim_make,
        .type = "(self: Sim, kind: string, where: Where, carrying: Values?) -> Object?",
        .about = "Makes an object, there from the next tick, and gives it at once: nil if\n"
                 "there is no such kind.",
    },
    Function{
        .name = "give",
        .function = sim_give,
        .type = "(self: Sim, object: Handle, where: Where) -> ()",
        .about = "Gives an object to another owner.",
    },
    Function{
        .name = "destroy",
        .function = sim_destroy,
        .type = "(self: Sim, object: Handle) -> ()",
        .about = "Destroys an object, and all it holds.",
    },
};

// require("@sim"): nothing, since it is there for its types alone, and
// there is nothing else to require.
int require(lua_State* L) {
    const char* path = luaL_checkstring(L, 1);
    if (std::string_view(path) != "@sim") {
        luaL_error(L, "require: there is no %s; a kind is given @sim", path);
    }
    lua_pushnil(L);
    return 1;
}

// What the scripts are given of Luau: its libraries, without what reaches
// outside or differs from run to run; the handles' ways; and the
// simulation.
void open(Vm& vm) {
    lua_State* L = vm.state;
    lua_callbacks(L)->userdata = &vm;
    luaL_openlibs(L);
    lua_pushcfunction(L, print, "print");
    lua_setglobal(L, "print");
    lua_pushcfunction(L, require, "require");
    lua_setglobal(L, "require");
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
    // Every object's handle is of the one kind of value, and they share
    // what is done with them.
    lua_pushlightuserdata(L, nullptr);
    lua_createtable(L, 0, 3);
    lua_pushcfunction(L, object_index, "index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, object_newindex, "newindex");
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, object_tostring, "tostring");
    lua_setfield(L, -2, "__tostring");
    lua_setmetatable(L, -2);
    lua_pop(L, 1);
    lua_createtable(L, 0, static_cast<int>(kFunctions.size()));
    for (const Function& function : kFunctions) {
        lua_pushcfunction(L, function.function, function.name);
        lua_setfield(L, -2, function.name);
    }
    lua_setreadonly(L, -1, 1);
    vm.sim_ref = lua_ref(L, -1);
    lua_pop(L, 1);
    luaL_sandbox(L);
}

// Runs a script, and gives back the functions of the table it gives:
// nothing, having said why, if it gives none.
std::optional<Functions> functions_of(Vm& vm, const std::filesystem::path& file) {
    const std::string source = files::read(file).value_or("");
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
    const auto function = [&](const char* called) {
        lua_getfield(L, -1, called);
        const std::optional<int> held =
            lua_isfunction(L, -1) ? std::optional(lua_ref(L, -1)) : std::nullopt;
        lua_pop(L, 1);
        return held;
    };
    const Functions functions{.step = function("step"), .used = function("used")};
    lua_pop(L, 1);
    if (!functions.step && !functions.used) {
        vm.report(file.filename().string() + " has neither a step nor a used function");
        return std::nullopt;
    }
    return functions;
}

} // namespace

std::string script_types() {
    std::string types = R"(--!strict
-- What the script of a kind of object is given, for the type checker and
-- for editors, brought in with require("@sim"). Written by
-- `ersatsz-luaucheck --write` from src/sim/scripts.cpp: change it there.

-- A spot in the world, which a script is given and hands on, and cannot
-- look into: scripts measure from objects, not from the world. There is no
-- such field: it only keeps a place from being taken for anything else.
export type Place = { read __place: true }

-- Any object, or a character: what of it is the simulation's to say.
export type Handle = {
    -- Its kind's name.
    read kind: string,
    -- What holds it, or nil if it lies.
    read owner: Object?,
    -- How fast it is going, in metres a second.
    read velocity: vector,
}

-- Another object, as a turn finds it: what it carries is there by name,
-- to be read and to be changed, and is nil if it carries nothing by that
-- name. What it is depends on the kind of the other, so it is not checked.
export type Object = {
    read kind: string,
    read owner: Object?,
    read velocity: vector,
    [string]: any,
}

-- The object whose turn it is, with what its kind says it carries.
export type Self<Carrying = {}> = Handle & {
    -- Has it go at so many metres a second this tick, if it can move.
    read go: (self: Handle, velocity: vector) -> (),
} & Carrying

-- What an object may carry, and what may go with a message.
export type Value = boolean | number | string | vector | Handle | Place
export type Values = { [string]: Value? }

-- Whose an object is to be: a place, for it to lie there, or an object or a
-- character, to hold it.
export type Where = Place | Handle

-- What was said, who by, if it was an object, and whatever went with it by
-- name, which is not checked.
export type Message = { read what: string, read from: Object?, read [string]: any }

-- The simulation. All that a turn asks of it is done as the tick ends, or
-- none of it is.
export type Sim = {
)";
    for (const Function& function : kFunctions) {
        types += "    -- ";
        for (const char c : function.about) {
            types += c;
            if (c == '\n') {
                types += "    -- ";
            }
        }
        types += "\n    read ";
        types += function.name;
        types += ": ";
        types += function.type;
        types += ",\n";
    }
    types += R"(}

-- What the script of a kind gives back: either of these, or both.
-- `Carrying` is what an object of the kind carries, by name. It is taken at
-- its word: nothing sees to it that an object is made with all of it.
export type Kind<Carrying = {}> = {
    -- A turn for each object of the kind, each tick.
    step: ((self: Self<Carrying>, sim: Sim) -> ())?,
    -- A turn when a player's character, `who`, uses one that it holds or
    -- that lies within its reach; and `with` is another object it holds, to
    -- use this one with, if it chose one. An object whose kind has no such
    -- function cannot be used.
    used: ((self: Self<Carrying>, sim: Sim, who: Object, with: Object?) -> ())?,
}

return nil
)";
    return types;
}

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
                      "there are no kinds of object in {}: nothing in the world will have a rule",
                      folder.string());
        return kinds;
    }
    std::ranges::sort(files);
    const std::shared_ptr<Vm> vm = std::make_shared<Vm>();
    open(*vm);
    for (const std::filesystem::path& file : files) {
        if (const std::optional<Functions> functions = functions_of(*vm, file)) {
            kinds.emplace(file.stem().string(), std::make_unique<Scripted>(vm, *functions));
        }
    }
    return kinds;
}

} // namespace sim
