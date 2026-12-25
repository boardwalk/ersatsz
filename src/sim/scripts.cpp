#include "sim/scripts.h"

#include "sim/script_functions.h"
#include "sim/script_math.h"
#include "sim/sim.h"

#include "files/files.h"
#include "logging/logging.h"
#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <ranges>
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

lua_State* make_lua_state() {
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    return L;
}

struct ValueReader;

// The Lua state that all kinds share, and the turn being taken.
struct ScriptState {
    ScriptState() : state(make_lua_state()), math(state) {}
    ~ScriptState() {
        lua_close(state);
    }
    ScriptState(const ScriptState&) = delete;
    ScriptState& operator=(const ScriptState&) = delete;
    ScriptState(ScriptState&&) = delete;
    ScriptState& operator=(ScriptState&&) = delete;

    lua_State* state;
    ScriptMath math;
    int sim_ref = LUA_NOREF;
    // The scripts that kinds share, by name, once they have run.
    int modules_ref = LUA_NOREF;
    // Stands for the object in a `get_` function (ValueReader).
    int value_reader_ref = LUA_NOREF;
    ValueReader** value_reader = nullptr;
    std::filesystem::path shared_folder;
};

// Kinds are part of the game, so an error in one is a bug. The game stops,
// because it cannot do without what the script should have done.
[[noreturn]] void stop_for_script_error(std::string_view what) {
    logging::log_error(kLog, "a script failed: {}", what);
    std::abort();
}

// Runs where the error happened, and adds the calls that led to it.
int add_trace(lua_State* L) {
    luaL_traceback(L, L, luaL_tolstring(L, 1, nullptr), 1);
    return 1;
}

// Calls the function under `count` arguments, for `results` results.
void call_script(lua_State* L, int count, int results) {
    const int handler = lua_gettop(L) - count;
    lua_pushcfunction(L, add_trace, "add_trace");
    lua_insert(L, handler);
    if (lua_pcall(L, count, results, handler) != LUA_OK) {
        const char* message = lua_tostring(L, -1);
        stop_for_script_error(message != nullptr ? message : "no message");
    }
    lua_remove(L, handler);
}

ScriptState& get_script_state(lua_State* L) {
    return *static_cast<ScriptState*>(lua_callbacks(L)->userdata);
}

// References to a script's functions, and the requests it declares.
struct Functions {
    std::optional<int> step;
    std::optional<int> use;
    std::optional<int> get_use_reach;
    std::optional<int> get_look;
    RequestTypes requests;
};

// Gives a `get_` function the values of an object, and notes which ones it reads.
struct ValueReader {
    const Values* values = nullptr;
    Values read_values;
};

int read_own_value(lua_State* L) {
    ValueReader* const reader = *static_cast<ValueReader**>(lua_touserdata(L, 1));
    const std::string_view name = luaL_checkstring(L, 2);
    if (reader == nullptr) {
        luaL_error(L, "the object of a get_ function cannot be used after it returns");
    }
    const Value* value = find_value(*reader->values, name);
    if (find_value(reader->read_values, name) == nullptr) {
        reader->read_values.emplace_back(name, value != nullptr ? *value : Value());
    }
    push_value(L, value != nullptr ? *value : Value());
    return 1;
}

// It is userdata, so a script cannot set a value or go through all of them.
void add_value_reader(ScriptState& vm) {
    lua_State* L = vm.state;
    vm.value_reader = static_cast<ValueReader**>(lua_newuserdata(L, sizeof(ValueReader*)));
    *vm.value_reader = nullptr;
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, read_own_value, "read_own_value");
    lua_setfield(L, -2, "__index");
    lua_setreadonly(L, -1, 1);
    lua_setmetatable(L, -2);
    vm.value_reader_ref = lua_ref(L, -1);
    lua_pop(L, 1);
}

// Returns the vector NAME of the table on top of the stack.
std::optional<world::Vec3> read_vector(lua_State* L, const char* name) {
    lua_getfield(L, -1, name);
    const float* parts = lua_tovector(L, -1);
    const std::optional<world::Vec3> read =
        parts != nullptr ? std::optional(world::Vec3(parts[0], parts[1], parts[2])) : std::nullopt;
    lua_pop(L, 1);
    return read;
}

// Reads and removes what a `get_look` function returned.
std::vector<LookPart> read_look_parts(lua_State* L) {
    if (!lua_istable(L, -1)) {
        stop_for_script_error("a get_look function does not return a list of parts");
    }
    std::vector<LookPart> parts;
    const int count = lua_objlen(L, -1);
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, -1, i);
        if (!lua_istable(L, -1)) {
            stop_for_script_error("a part of a look is not a table");
        }
        lua_getfield(L, -1, "shape");
        const std::string_view shape = luaL_tolstring(L, -1, nullptr);
        const bool is_capsule = shape == "capsule";
        const bool is_known = is_capsule || shape == "box";
        lua_pop(L, 2);
        const std::optional<world::Vec3> size = read_vector(L, "size");
        const std::optional<world::Vec3> color = read_vector(L, "color");
        if (!is_known || !size || !color) {
            stop_for_script_error("a part of a look needs a known shape, a size and a color");
        }
        parts.push_back({
            .shape = is_capsule ? LookShape::Capsule : LookShape::Box,
            .size = *size,
            .middle = read_vector(L, "middle").value_or(world::Vec3()),
            .color = *color,
        });
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return parts;
}

// Reads and removes what a `get_use_reach` function returned.
std::optional<float> read_use_reach(lua_State* L) {
    if (!lua_isnoneornil(L, -1) && lua_type(L, -1) != LUA_TNUMBER) {
        stop_for_script_error("a get_use_reach function does not return a number or nil");
    }
    const std::optional<float> reach =
        lua_isnil(L, -1) ? std::nullopt : std::optional(static_cast<float>(lua_tonumber(L, -1)));
    lua_pop(L, 1);
    return reach;
}

// In metres, for a kind that has a `use` function but does not say.
constexpr float kUseReach = 1.75F;

class ScriptedKind final : public Kind {
public:
    ScriptedKind(std::shared_ptr<ScriptState> vm, Functions functions)
        : vm_(std::move(vm)), functions_(std::move(functions)) {}

    void step(Turn& turn) const override {
        if (functions_.step) {
            call(turn, *functions_.step, {});
        }
    }

    [[nodiscard]] Answer<std::optional<float>> get_use_reach(const Values& values) const override {
        if (!functions_.use) {
            return {};
        }
        if (!functions_.get_use_reach) {
            return {.result = kUseReach, .read_values = {}};
        }
        return ask<std::optional<float>>(*functions_.get_use_reach, values, read_use_reach);
    }

    void use(Turn& turn, ObjectId character, ObjectId with) const override {
        if (functions_.use) {
            call(turn, *functions_.use, {character, with});
        }
    }

    [[nodiscard]] Answer<std::optional<Look>> get_look(const Values& values) const override {
        if (!functions_.get_look) {
            return {};
        }
        return ask<std::optional<Look>>(*functions_.get_look, values, [](lua_State* L) {
            return Look{.parts = read_look_parts(L)};
        });
    }

    [[nodiscard]] const RequestTypes& get_request_types() const override {
        return functions_.requests;
    }

private:
    // Without a turn, even during one, so the script can only read the values.
    // `read` takes the result off the stack.
    template <typename T, typename Read>
    [[nodiscard]] Answer<T> ask(int function, const Values& values, Read read) const {
        lua_State* L = vm_->state;
        ValueReader reader{.values = &values, .read_values = {}};
        *vm_->value_reader = &reader;
        Turn* const outer = replace_turn(L, nullptr);
        lua_getref(L, function);
        lua_getref(L, vm_->value_reader_ref);
        call_script(L, 1, 1);
        replace_turn(L, outer);
        *vm_->value_reader = nullptr;
        return {.result = read(L), .read_values = std::move(reader.read_values)};
    }

    void call(Turn& turn, int function, std::initializer_list<ObjectId> arguments) const {
        lua_State* L = vm_->state;
        // One turn can start another, by using an object.
        Turn* const outer = replace_turn(L, &turn);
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
        call_script(L, 2 + static_cast<int>(arguments.size()), 0);
        replace_turn(L, outer);
    }

    std::shared_ptr<ScriptState> vm_;
    Functions functions_;
};

// Pushes the script as a function, or an error. Returns false for an error.
bool load_script(lua_State* L, const ScriptState& vm, const std::filesystem::path& file,
                 const std::string& source) {
    const std::string chunk_name = "=" + file.filename().string();
    const ScriptMath::Bytecode code = vm.math.make_bytecode(source);
    return luau_load(L, chunk_name.c_str(), code.bytes.get(), code.size, 0) == 0;
}

constexpr std::string_view kSharedPrefix = "./shared/";

// Returns nil for "@sim", which scripts require only for its types. Runs a
// script that kinds share once, and returns what it returned.
int require(lua_State* L) {
    const std::string_view path = luaL_checkstring(L, 1);
    if (path == "@sim") {
        lua_pushnil(L);
        return 1;
    }
    const std::string name(path.substr(std::min(path.size(), kSharedPrefix.size())));
    const bool is_plain = !name.empty() && std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    });
    if (!path.starts_with(kSharedPrefix) || !is_plain) {
        luaL_error(L, "require: \"%s\" must be @sim, or ./shared/NAME for a shared script",
                   std::string(path).c_str());
    }
    const ScriptState& vm = get_script_state(L);
    lua_getref(L, vm.modules_ref);
    lua_getfield(L, -1, name.c_str());
    if (!lua_isnil(L, -1)) {
        return 1;
    }
    lua_pop(L, 1);
    const std::filesystem::path file = vm.shared_folder / (name + ".luau");
    const std::optional<std::string> source = files::read(file);
    if (!source) {
        luaL_error(L, "require: %s does not exist", file.string().c_str());
    }
    if (!load_script(L, vm, file, *source)) {
        lua_error(L);
    }
    lua_call(L, 0, 1);
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, name.c_str());
    return 1;
}

// Removes everything that could make machines differ.
void open_libraries(ScriptState& vm) {
    lua_State* L = vm.state;
    lua_callbacks(L)->userdata = &vm;
    lua_pushcfunction(L, print, "print");
    lua_setglobal(L, "print");
    lua_pushcfunction(L, require, "require");
    lua_setglobal(L, "require");
    for (const char* gone : {"os", "debug"}) {
        lua_pushnil(L);
        lua_setglobal(L, gone);
    }
    add_object_fields(L);
    const std::span<const ScriptFunction> functions = get_script_functions();
    lua_createtable(L, 0, static_cast<int>(functions.size()) + 1);
    for (const ScriptFunction& function : functions) {
        lua_pushcfunction(L, function.function, function.name);
        lua_setfield(L, -2, function.name);
    }
    lua_pushnumber(L, 1.0 / kTicksPerSecond);
    lua_setfield(L, -2, "tick_seconds");
    lua_setreadonly(L, -1, 1);
    vm.sim_ref = lua_ref(L, -1);
    lua_pop(L, 1);
    lua_newtable(L);
    vm.modules_ref = lua_ref(L, -1);
    lua_pop(L, 1);
    add_value_reader(vm);
    luaL_sandbox(L);
}

constexpr std::array<std::pair<std::string_view, ValueType>, 5> kValueTypes = {
    {
        {"boolean", ValueType::Boolean},
        {"number", ValueType::Number},
        {"string", ValueType::String},
        {"vector", ValueType::Vector},
        {"object", ValueType::Object},
    },
};

// Reads the table on top of the stack: the type of each value of a request.
std::map<std::string, ValueType, std::less<>> read_value_types(lua_State* L,
                                                               const std::string& what) {
    if (!lua_istable(L, -1)) {
        stop_for_script_error(what + " is not a table");
    }
    std::map<std::string, ValueType, std::less<>> types;
    for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1)) {
        const std::string name = luaL_tolstring(L, -2, nullptr);
        const std::string_view type = luaL_tolstring(L, -2, nullptr);
        const auto* found =
            std::ranges::find(kValueTypes, type, &std::pair<std::string_view, ValueType>::first);
        if (found == kValueTypes.end() || name == "what" || name == "from") {
            stop_for_script_error(std::format("{}.{} cannot be a {}", what, name, type));
        }
        types.emplace(name, found->second);
        lua_pop(L, 2);
    }
    return types;
}

// Loads and runs the script of a kind.
Functions load_functions(const ScriptState& vm, const std::filesystem::path& file) {
    const std::string source = files::read(file).value_or("");
    const std::string script = file.filename().string();
    lua_State* L = vm.state;
    if (!load_script(L, vm, file, source)) {
        stop_for_script_error(lua_tostring(L, -1));
    }
    call_script(L, 0, 1);
    if (!lua_istable(L, -1)) {
        stop_for_script_error(script + " does not return a table");
    }
    const auto get_function = [&](const char* name) {
        lua_getfield(L, -1, name);
        const std::optional<int> reference =
            lua_isfunction(L, -1) ? std::optional(lua_ref(L, -1)) : std::nullopt;
        lua_pop(L, 1);
        return reference;
    };
    Functions functions{
        .step = get_function("step"),
        .use = get_function("use"),
        .get_use_reach = get_function("get_use_reach"),
        .get_look = get_function("get_look"),
        .requests = {},
    };
    lua_getfield(L, -1, "requests");
    if (lua_istable(L, -1)) {
        for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1)) {
            const std::string name = luaL_tolstring(L, -2, nullptr);
            lua_pop(L, 1);
            functions.requests.emplace(
                name, read_value_types(L, std::format("{}: requests.{}", script, name)));
        }
    }
    lua_pop(L, 2);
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

-- Another object. Its values can be read by name, and are nil if it does not
-- have them. They depend on its kind, so they are not type-checked. Only its
-- own turn can set them.
export type Object = {
    read kind: string,
    read owner: Object?,
    read velocity: vector,
    read [string]: any,
}

-- The object whose turn it is, with the values of its kind.
export type Self<Carrying = {}> = Handle & Carrying

-- The values that objects and messages can have.
export type Value = boolean | number | string | vector | Handle | Place
export type Values = { [string]: Value? }

-- A place to lie at, or an object or character to hold it.
export type Where = Place | Handle

-- A message, with its values by name. They are not type-checked.
export type Message = { read what: string, read from: Object?, read [string]: any }

-- The values of a request, each with the name of its type.
export type RequestValues = {
    [string]: "boolean" | "number" | "string" | "vector" | "object",
}

-- What to draw for an object, as a list of parts.
export type Look = { Part }
export type Part = {
    shape: "box" | "capsule",
    -- In metres.
    size: vector,
    -- From the object's place, or zero. If the object has a body, x is the way
    -- that it faces, and otherwise east.
    middle: vector?,
    -- Red, green and blue, from 0 to 1.
    color: vector,
}

-- The simulation. A turn sees its own object's values and motion as they are
-- now, and all else as it was when the tick began. What it changes is applied
-- together when the tick ends, or not at all, but its body moves at once.
export type Sim = {
    -- The length of a tick, in seconds.
    read tick_seconds: number,
)";
    for (const ScriptFunction& function : get_script_functions()) {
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

-- A script returns one of these, with any of the functions. `Carrying` is the
-- type of the object's values. Nothing checks that an object is made with all
-- of them.
export type Kind<Carrying = {}> = {
    -- Runs every tick for each object of the kind that lies in the world.
    step: ((self: Self<Carrying>, sim: Sim) -> ())?,
    -- Runs when another object uses this one (`sim:use`). `with` is another
    -- object that the user chose to use it with. It may do nothing.
    use: ((self: Self<Carrying>, sim: Sim, who: Object, with: Object?) -> ())?,

    -- The `get_` functions return something about an object from its values,
    -- which they cannot change. They are only called again when a value that
    -- they read has changed.

    -- Returns how far away the object can be used from, in metres, or nil if it
    -- is no use now. Without this function, it is 1.75 for a kind with `use`.
    -- Characters prefer objects with a longer reach.
    get_use_reach: ((self: Carrying) -> number?)?,
    -- Returns what the object looks like. Only the program that draws calls it.
    -- Without this function, only a marker shows the object.
    get_look: ((self: Carrying) -> Look)?,

    -- What a character's player can ask of it, by name (`sim:get_requests`).
    -- They come from other machines, so anything not declared is ignored.
    requests: { [string]: RequestValues }?,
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
    vm->shared_folder = folder / "shared";
    open_libraries(*vm);
    for (const std::filesystem::path& file : files) {
        kinds.emplace(file.stem().string(),
                      std::make_unique<ScriptedKind>(vm, load_functions(*vm, file)));
    }
    return kinds;
}

} // namespace sim
