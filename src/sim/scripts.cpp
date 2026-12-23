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
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <system_error>
#include <utility>

namespace sim {

namespace {

const logging::Tag kLog("sim.kinds");

int print(lua_State* L) {
    std::string line;
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        std::size_t size = 0;
        const char* text = luaL_tolstring(L, i, &size);
        line.append(i > 1 ? "\t" : "").append(text, size);
        lua_pop(L, 1);
    }
    logging::log_info(kLog, "{}", line);
    return 0;
}

constexpr int kPlaceTag = 1;

// The Lua state that all kinds share, and the turn being taken.
struct ScriptState {
    ScriptState() : state(luaL_newstate()) {}
    ~ScriptState() {
        lua_close(state);
    }
    ScriptState(const ScriptState&) = delete;
    ScriptState& operator=(const ScriptState&) = delete;
    ScriptState(ScriptState&&) = delete;
    ScriptState& operator=(ScriptState&&) = delete;

    void report(const std::string& what) {
        if (reported.insert(what).second) {
            logging::log_error(kLog, "{}", what);
        }
    }

    lua_State* state;
    Turn* turn = nullptr;
    int sim_ref = LUA_NOREF;
    std::set<std::string> reported;
};

ScriptState& get_script_state(lua_State* L) {
    return *static_cast<ScriptState*>(lua_callbacks(L)->userdata);
}

Turn& get_turn(lua_State* L) {
    Turn* turn = get_script_state(L).turn;
    if (turn == nullptr) {
        luaL_error(L, "only the step and used functions of a kind can do this");
    }
    return *turn;
}

// Scripts hold an object as its id, stored in a pointer that is never
// followed.
void push_object(lua_State* L, ObjectId id) {
    // NOLINTNEXTLINE(performance-no-int-to-ptr): the id is carried, not pointed at.
    lua_pushlightuserdata(L, reinterpret_cast<void*>(static_cast<std::uintptr_t>(id)));
}

ObjectId get_object(lua_State* L, int index) {
    luaL_checktype(L, index, LUA_TLIGHTUSERDATA);
    return static_cast<ObjectId>(reinterpret_cast<std::uintptr_t>(lua_tolightuserdata(L, index)));
}

void push_value(lua_State* L, const Value& value) {
    if (const bool* boolean = std::get_if<bool>(&value)) {
        lua_pushboolean(L, *boolean ? 1 : 0);
    } else if (const double* number = std::get_if<double>(&value)) {
        lua_pushnumber(L, *number);
    } else if (const auto* text = std::get_if<std::string>(&value)) {
        lua_pushlstring(L, text->data(), text->size());
    } else if (const auto* metres = std::get_if<world::Vec3>(&value)) {
        lua_pushvector(L, metres->x, metres->y, metres->z);
    } else if (const ObjectRef* object = std::get_if<ObjectRef>(&value)) {
        push_object(L, object->id);
    } else if (const auto* position = std::get_if<world::Position>(&value)) {
        void* memory = lua_newuserdatatagged(L, sizeof(world::Position), kPlaceTag);
        new (memory) world::Position(*position);
    } else {
        lua_pushnil(L);
    }
}

Value get_value(lua_State* L, int index) {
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
        return ObjectRef{.id = get_object(L, index)};
    case LUA_TUSERDATA:
        if (const void* position = lua_touserdatatagged(L, index, kPlaceTag)) {
            return *static_cast<const world::Position*>(position);
        }
        break;
    default:
        break;
    }
    luaL_error(L, "a value must be a boolean, number, string, vector, object or place");
}

Values get_values(lua_State* L, int index) {
    Values values;
    if (lua_isnoneornil(L, index)) {
        return values;
    }
    luaL_checktype(L, index, LUA_TTABLE);
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            set_value(values, lua_tostring(L, -2), get_value(L, lua_gettop(L)));
        }
        lua_pop(L, 1);
    }
    return values;
}

// self:go(velocity)
int set_object_velocity(lua_State* L) {
    Turn& turn = get_turn(L);
    if (get_object(L, 1) != turn.get_self()) {
        luaL_error(L, "an object can only move itself");
    }
    const float* metres = luaL_checkvector(L, 2);
    turn.set_velocity(world::Vec3(metres[0], metres[1], metres[2])); // NOLINT(*-pointer-arithmetic)
    return 0;
}

// object.NAME
int read_object_field(lua_State* L) {
    const Turn& turn = get_turn(L);
    const ObjectId id = get_object(L, 1);
    const std::string_view name = luaL_checkstring(L, 2);
    if (name == "go") {
        lua_pushcfunction(L, set_object_velocity, "go");
        return 1;
    }
    if (name == "kind" || name == "velocity" || name == "owner") {
        const std::optional<ObjectInfo> info = turn.find_object(id);
        if (!info || (name == "owner" && info->owner == 0)) {
            lua_pushnil(L);
        } else if (name == "kind") {
            lua_pushlstring(L, info->kind.data(), info->kind.size());
        } else if (name == "owner") {
            push_object(L, info->owner);
        } else {
            lua_pushvector(L, info->velocity.x, info->velocity.y, info->velocity.z);
        }
        return 1;
    }
    const Value* value = turn.get_value(id, name);
    push_value(L, value != nullptr ? *value : Value());
    return 1;
}

// object.NAME = value
int write_object_field(lua_State* L) {
    Turn& turn = get_turn(L);
    const ObjectId id = get_object(L, 1);
    const char* name = luaL_checkstring(L, 2);
    const std::string_view field = name;
    if (field == "go" || field == "kind" || field == "velocity" || field == "owner") {
        luaL_error(L, "an object's %s cannot be changed", name);
    }
    turn.set_value(id, field, get_value(L, 3));
    return 0;
}

int format_object(lua_State* L) {
    const std::string digits = std::to_string(get_object(L, 1));
    lua_pushlstring(L, digits.data(), digits.size());
    return 1;
}

void check_self(lua_State* L, const Turn& turn, int index) {
    if (get_object(L, index) != turn.get_self()) {
        luaL_error(L, "the first argument must be self");
    }
}

Destination get_destination(lua_State* L, int index) {
    if (lua_type(L, index) == LUA_TLIGHTUSERDATA) {
        return get_object(L, index);
    }
    if (const void* position = lua_touserdatatagged(L, index, kPlaceTag)) {
        return *static_cast<const world::Position*>(position);
    }
    luaL_error(L, "expected a place, or an object that will hold it");
}

// sim:find_near(self, metres)
int find_near(lua_State* L) {
    const Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    const std::vector<ObjectId> ids = turn.find_near(static_cast<float>(luaL_checknumber(L, 3)));
    lua_createtable(L, static_cast<int>(ids.size()), 0);
    for (const auto [index, id] : std::views::enumerate(ids)) {
        push_object(L, id);
        lua_rawseti(L, -2, static_cast<int>(index) + 1);
    }
    return 1;
}

// sim:get_offset(self, other)
int get_offset_to(lua_State* L) {
    const Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    const world::Vec3 offset = turn.get_offset_to(get_object(L, 3));
    lua_pushvector(L, offset.x, offset.y, offset.z);
    return 1;
}

// sim:get_held(holder)
int get_held_objects(lua_State* L) {
    const std::vector<ObjectId> ids = get_turn(L).get_held_objects(get_object(L, 2));
    lua_createtable(L, static_cast<int>(ids.size()), 0);
    for (const auto [index, id] : std::views::enumerate(ids)) {
        push_object(L, id);
        lua_rawseti(L, -2, static_cast<int>(index) + 1);
    }
    return 1;
}

// sim:get_messages(self)
int get_messages(lua_State* L) {
    const Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    const std::vector<Message>& messages = turn.get_messages();
    lua_createtable(L, static_cast<int>(messages.size()), 0);
    for (const auto& [index, message] : std::views::enumerate(messages)) {
        lua_createtable(L, 0, static_cast<int>(message.values.size()) + 2);
        for (const auto& [name, value] : message.values) {
            push_value(L, value);
            lua_setfield(L, -2, name.c_str());
        }
        lua_pushlstring(L, message.name.data(), message.name.size());
        lua_setfield(L, -2, "what");
        if (message.from != 0) {
            push_object(L, message.from);
            lua_setfield(L, -2, "from");
        }
        lua_rawseti(L, -2, static_cast<int>(index) + 1);
    }
    return 1;
}

// sim:send(to, what, with)
int send_message(lua_State* L) {
    Turn& turn = get_turn(L);
    const ObjectId to = get_object(L, 2);
    std::string name = luaL_checkstring(L, 3);
    turn.send_message(to, std::move(name), get_values(L, 4));
    return 0;
}

// sim:send_to_world(what, with)
int send_to_world(lua_State* L) {
    Turn& turn = get_turn(L);
    std::string name = luaL_checkstring(L, 2);
    turn.send_to_world(std::move(name), get_values(L, 3));
    return 0;
}

// sim:make(kind, where, values)
int make_object(lua_State* L) {
    Turn& turn = get_turn(L);
    const std::string_view kind = luaL_checkstring(L, 2);
    const ObjectId id = turn.make(kind, get_destination(L, 3), get_values(L, 4));
    if (id == 0) {
        lua_pushnil(L);
    } else {
        push_object(L, id);
    }
    return 1;
}

// sim:give(object, where)
int give_object(lua_State* L) {
    get_turn(L).give(get_object(L, 2), get_destination(L, 3));
    return 0;
}

// sim:destroy(object)
int destroy_object(lua_State* L) {
    get_turn(L).destroy(get_object(L, 2));
    return 0;
}

// References to the script's functions.
struct Functions {
    std::optional<int> step;
    std::optional<int> use;
};

class ScriptedKind final : public Kind {
public:
    ScriptedKind(std::shared_ptr<ScriptState> vm, Functions functions)
        : vm_(std::move(vm)), functions_(functions) {}

    void step(Turn& turn) const override {
        if (functions_.step) {
            call(turn, *functions_.step, {});
        }
    }

    [[nodiscard]] bool is_usable() const override {
        return functions_.use.has_value();
    }

    void use(Turn& turn, ObjectId character, ObjectId with) const override {
        if (functions_.use) {
            call(turn, *functions_.use, {character, with});
        }
    }

private:
    void call(Turn& turn, int function, std::initializer_list<ObjectId> arguments) const {
        lua_State* L = vm_->state;
        vm_->turn = &turn;
        lua_getref(L, function);
        push_object(L, turn.get_self());
        lua_getref(L, vm_->sim_ref);
        for (const ObjectId argument : arguments) {
            if (argument != 0) {
                push_object(L, argument);
            } else {
                lua_pushnil(L);
            }
        }
        if (lua_pcall(L, 2 + static_cast<int>(arguments.size()), 0, 0) != LUA_OK) {
            const char* message = lua_tostring(L, -1);
            vm_->report(message != nullptr ? message : "the script failed without a message");
            lua_pop(L, 1);
        }
        vm_->turn = nullptr;
    }

    std::shared_ptr<ScriptState> vm_;
    Functions functions_;
};

// A function of `sim`, with its Luau type and description.
struct ScriptFunction {
    const char* name;
    lua_CFunction function;
    const char* type;
    std::string_view about;
};
constexpr std::array<ScriptFunction, 9> kFunctions = {
    ScriptFunction{
        .name = "find_near",
        .function = find_near,
        .type = "(self: Sim, me: Handle, metres: number) -> { Object }",
        .about = "Returns the characters, and the objects on the ground, within a distance of\n"
                 "this one, lowest id first. A partition gets everything in it.",
    },
    ScriptFunction{
        .name = "get_offset",
        .function = get_offset_to,
        .type = "(self: Sim, me: Handle, other: Handle) -> vector",
        .about = "Returns the offset in metres from this object to the other.",
    },
    ScriptFunction{
        .name = "get_held",
        .function = get_held_objects,
        .type = "(self: Sim, by: Handle) -> { Object }",
        .about = "Returns what an object or character holds, lowest id first.",
    },
    ScriptFunction{
        .name = "get_messages",
        .function = get_messages,
        .type = "(self: Sim, me: Handle) -> { Message }",
        .about = "Returns the messages sent to this object since its last turn.",
    },
    ScriptFunction{
        .name = "send",
        .function = send_message,
        .type = "(self: Sim, to: Handle, what: string, with: Values?) -> ()",
        .about = "Sends a message to another object, for its next turn. It may never be read.",
    },
    ScriptFunction{
        .name = "send_to_world",
        .function = send_to_world,
        .type = "(self: Sim, what: string, with: Values?) -> ()",
        .about = "Sends a message to the host, which reads it after the tick.",
    },
    ScriptFunction{
        .name = "make",
        .function = make_object,
        .type = "(self: Sim, kind: string, where: Where, carrying: Values?) -> Object?",
        .about = "Creates an object, which exists from the next tick. Returns nil if the kind\n"
                 "does not exist.",
    },
    ScriptFunction{
        .name = "give",
        .function = give_object,
        .type = "(self: Sim, object: Handle, where: Where) -> ()",
        .about = "Gives an object to another holder, or puts it down at a place.",
    },
    ScriptFunction{
        .name = "destroy",
        .function = destroy_object,
        .type = "(self: Sim, object: Handle) -> ()",
        .about = "Destroys an object and everything it holds.",
    },
};

// Scripts require "@sim" only for its types, so this returns nil.
int require(lua_State* L) {
    const char* path = luaL_checkstring(L, 1);
    if (std::string_view(path) != "@sim") {
        luaL_error(L, "require: %s does not exist; use @sim", path);
    }
    lua_pushnil(L);
    return 1;
}

// Removes everything that could make machines differ.
void open_libraries(ScriptState& vm) {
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
    // All light userdata share one metatable.
    lua_pushlightuserdata(L, nullptr);
    lua_createtable(L, 0, 3);
    lua_pushcfunction(L, read_object_field, "index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, write_object_field, "newindex");
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, format_object, "tostring");
    lua_setfield(L, -2, "__tostring");
    lua_setmetatable(L, -2);
    lua_pop(L, 1);
    lua_createtable(L, 0, static_cast<int>(kFunctions.size()));
    for (const ScriptFunction& function : kFunctions) {
        lua_pushcfunction(L, function.function, function.name);
        lua_setfield(L, -2, function.name);
    }
    lua_setreadonly(L, -1, 1);
    vm.sim_ref = lua_ref(L, -1);
    lua_pop(L, 1);
    luaL_sandbox(L);
}

std::optional<Functions> load_functions(ScriptState& vm, const std::filesystem::path& file) {
    const std::string source = files::read(file).value_or("");
    const std::string chunk_name = "=" + file.filename().string();
    lua_State* L = vm.state;
    std::size_t size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), nullptr, &size);
    const int loaded = luau_load(L, chunk_name.c_str(), bytecode, size, 0);
    std::free(bytecode); // NOLINT(*-no-malloc, *-owning-memory): Luau's to free so.
    if (loaded != 0 || lua_pcall(L, 0, 1, 0) != LUA_OK) {
        const char* message = lua_tostring(L, -1);
        vm.report(message != nullptr ? message : file.string() + " could not be run");
        lua_pop(L, 1);
        return std::nullopt;
    }
    if (!lua_istable(L, -1)) {
        vm.report(file.filename().string() + " does not return a table");
        lua_pop(L, 1);
        return std::nullopt;
    }
    const auto get_function = [&](const char* name) {
        lua_getfield(L, -1, name);
        const std::optional<int> reference =
            lua_isfunction(L, -1) ? std::optional(lua_ref(L, -1)) : std::nullopt;
        lua_pop(L, 1);
        return reference;
    };
    const Functions functions{.step = get_function("step"), .use = get_function("used")};
    lua_pop(L, 1);
    if (!functions.step && !functions.use) {
        vm.report(file.filename().string() + " has no step or used function");
        return std::nullopt;
    }
    return functions;
}

} // namespace

std::string get_script_types() {
    std::string types = R"(--!strict
-- The types that the scripts of kinds use, from require("@sim").
-- `ersatsz-luaucheck --write` generates this file from src/sim/scripts.cpp, so
-- make changes there. docs/simulation.md explains objects and turns.

-- A position in the world. Scripts can pass it on but not look inside: the
-- field does not exist, and only keeps other tables from being accepted.
export type Place = { read __place: true }

-- Any object or character.
export type Handle = {
    read kind: string,
    -- Whoever holds it, or nil if it lies in the world.
    read owner: Object?,
    -- In metres per second.
    read velocity: vector,
}

-- Another object. Its values can be read and set by name, and are nil if it
-- does not have them. They depend on its kind, so they are not type-checked.
export type Object = {
    read kind: string,
    read owner: Object?,
    read velocity: vector,
    [string]: any,
}

-- The object whose turn it is, with the values of its kind.
export type Self<Carrying = {}> = Handle & {
    -- Moves it at a velocity for this tick, if it can walk.
    read go: (self: Handle, velocity: vector) -> (),
} & Carrying

-- The values that objects and messages can have.
export type Value = boolean | number | string | vector | Handle | Place
export type Values = { [string]: Value? }

-- A place to lie at, or an object or character to hold it.
export type Where = Place | Handle

-- A message, with its values by name. They are not type-checked.
export type Message = { read what: string, read from: Object?, read [string]: any }

-- The simulation. The changes that a turn asks for are applied together when
-- the tick ends, or not at all.
export type Sim = {
)";
    for (const ScriptFunction& function : kFunctions) {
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

-- A script returns one of these, with either function or both. `Carrying` is
-- the type of the object's values. Nothing checks that an object is made with
-- all of them.
export type Kind<Carrying = {}> = {
    -- Runs every tick for each object of the kind that lies in the world.
    step: ((self: Self<Carrying>, sim: Sim) -> ())?,
    -- Runs when a player's character uses the object. `with` is another object
    -- that the character chose to use it with. Without this function, the
    -- object cannot be used.
    used: ((self: Self<Carrying>, sim: Sim, who: Object, with: Object?) -> ())?,
}

return nil
)";
    return types;
}

Kinds load_kinds(const std::filesystem::path& folder) {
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
        logging::log_warning(kLog, "no kinds of object found in {}, so objects will do nothing",
                             folder.string());
        return kinds;
    }
    std::ranges::sort(files);
    const std::shared_ptr<ScriptState> vm = std::make_shared<ScriptState>();
    open_libraries(*vm);
    for (const std::filesystem::path& file : files) {
        if (const std::optional<Functions> functions = load_functions(*vm, file)) {
            kinds.emplace(file.stem().string(), std::make_unique<ScriptedKind>(vm, *functions));
        }
    }
    return kinds;
}

} // namespace sim
