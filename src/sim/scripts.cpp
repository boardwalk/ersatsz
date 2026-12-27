#include "sim/scripts.h"

#include "sim/script_functions.h"
#include "sim/sim.h"

#include "logging/logging.h"
#include "lua.h"
#include "lualib.h"
#include "script/machine.h"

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

struct ValueReader;

// The scripts that all kinds share, and the turn being taken.
struct ScriptState {
    explicit ScriptState(std::filesystem::path game)
        : machine(kLog, std::move(game), "@sim"), state(machine.get_state()) {}

    script::Machine machine;
    lua_State* state;
    int sim_ref = LUA_NOREF;
    double turn_seconds = 0.0; // the value in the table at sim_ref
    // These stand for the object and its motion in a `get_` function.
    struct ReaderSlot {
        int ref = LUA_NOREF;
        ValueReader** reader = nullptr;
    };
    ReaderSlot object_reader;
    ReaderSlot motion_reader;
};

// References to a script's functions, and the requests it declares.
struct Functions {
    std::optional<int> step;
    std::optional<int> use;
    std::optional<int> get_use_reach;
    std::optional<int> get_decay_time;
    std::optional<int> get_look;
    std::optional<int> get_animations;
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
        luaL_error(L, "what a get_ function gets cannot be used after it returns");
    }
    const Value* value = find_value(*reader->values, name);
    if (find_value(reader->read_values, name) == nullptr) {
        reader->read_values.emplace_back(name, value != nullptr ? *value : Value());
    }
    push_value(L, value != nullptr ? *value : Value());
    return 1;
}

// It is userdata, so a script cannot set a value or go through all of them.
ScriptState::ReaderSlot add_value_reader(lua_State* L) {
    ScriptState::ReaderSlot slot;
    slot.reader = static_cast<ValueReader**>(lua_newuserdata(L, sizeof(ValueReader*)));
    *slot.reader = nullptr;
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, read_own_value, "read_own_value");
    lua_setfield(L, -2, "__index");
    lua_setreadonly(L, -1, 1);
    lua_setmetatable(L, -2);
    slot.ref = lua_ref(L, -1);
    lua_pop(L, 1);
    return slot;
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

// Returns the text NAME of the table on top of the stack.
std::optional<std::string> read_text(lua_State* L, const char* name) {
    lua_getfield(L, -1, name);
    std::optional<std::string> read;
    if (lua_type(L, -1) == LUA_TSTRING) {
        read = lua_tostring(L, -1);
    }
    lua_pop(L, 1);
    return read;
}

// Returns the number NAME of the table on top of the stack.
std::optional<float> read_number(lua_State* L, const char* name) {
    lua_getfield(L, -1, name);
    std::optional<float> read;
    if (lua_type(L, -1) == LUA_TNUMBER) {
        read = static_cast<float>(lua_tonumber(L, -1));
    }
    lua_pop(L, 1);
    return read;
}

// Reads the list `paces` of the table on top of the stack.
std::vector<Animation::Pace> read_paces(const script::Machine& machine) {
    lua_State* L = machine.get_state();
    std::vector<Animation::Pace> paces;
    lua_getfield(L, -1, "paces");
    const int count = lua_istable(L, -1) ? lua_objlen(L, -1) : 0;
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, -1, i);
        const bool is_table = lua_istable(L, -1);
        const std::optional<std::string> clip = is_table ? read_text(L, "clip") : std::nullopt;
        const std::optional<float> speed = is_table ? read_number(L, "speed") : std::nullopt;
        if (!clip || !speed || *speed <= (paces.empty() ? 0.0F : paces.back().speed)) {
            machine.stop(
                "each pace of an animation needs a clip, and a higher speed than the last");
        }
        paces.push_back({.clip = *clip, .speed = *speed});
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return paces;
}

// Reads the box on top of the stack.
LookPart read_look_box(const script::Machine& machine) {
    lua_State* L = machine.get_state();
    const std::optional<world::Vec3> size = read_vector(L, "size");
    const std::optional<world::Vec3> color = read_vector(L, "color");
    if (!size || !color) {
        machine.stop("a box in a look needs a size and a color");
    }
    return {
        .size = *size,
        .middle = read_vector(L, "middle").value_or(world::Vec3()),
        .color = *color,
    };
}

// Reads the list `attached` of the model on top of the stack.
std::vector<LookModel::Attached> read_attached(const script::Machine& machine) {
    lua_State* L = machine.get_state();
    std::vector<LookModel::Attached> attached;
    lua_getfield(L, -1, "attached");
    const int count = lua_istable(L, -1) ? lua_objlen(L, -1) : 0;
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, -1, i);
        std::optional<std::string> bone = lua_istable(L, -1) ? read_text(L, "bone") : std::nullopt;
        if (!bone) {
            machine.stop("each box attached to a model needs a bone");
        }
        attached.push_back({.bone = std::move(*bone), .box = read_look_box(machine)});
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return attached;
}

// Reads the part of a look on top of the stack.
LookModel read_look_model(const script::Machine& machine) {
    lua_State* L = machine.get_state();
    std::optional<std::string> file = read_text(L, "file");
    const std::optional<float> height = read_number(L, "height");
    const std::optional<world::Vec3> color = read_vector(L, "color");
    if (!file || !height || !color) {
        machine.stop("a model in a look needs a file, a height and a color");
    }
    return {
        .file = std::move(*file),
        .height = *height,
        .color = *color,
        .attached = read_attached(machine),
    };
}

// Reads the animation on top of the stack.
Animation read_animation(const script::Machine& machine) {
    lua_State* L = machine.get_state();
    if (!lua_istable(L, -1)) {
        machine.stop("an animation is not a table");
    }
    Animation animation{
        .clip = read_text(L, "clip").value_or(std::string()),
        .from = read_number(L, "from").value_or(0.0F),
        .speed = read_number(L, "speed").value_or(1.0F),
        .once = false,
        .at = read_number(L, "at"),
        .above = read_text(L, "above").value_or(std::string()),
        .fade = read_number(L, "fade"),
        .paces = read_paces(machine),
    };
    lua_getfield(L, -1, "once");
    animation.once = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    if (animation.clip.empty() == animation.paces.empty()) {
        machine.stop("an animation needs either a clip or paces");
    }
    return animation;
}

// Reads and removes what a `get_animations` function returned.
std::vector<Animation> read_animations(const script::Machine& machine) {
    lua_State* L = machine.get_state();
    if (!lua_istable(L, -1)) {
        machine.stop("a get_animations function does not return a list");
    }
    std::vector<Animation> animations;
    const int count = lua_objlen(L, -1);
    animations.reserve(static_cast<std::size_t>(count));
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, -1, i);
        animations.push_back(read_animation(machine));
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return animations;
}

// Reads and removes what a `get_look` function returned.
Look read_look(const script::Machine& machine) {
    lua_State* L = machine.get_state();
    if (!lua_istable(L, -1)) {
        machine.stop("a get_look function does not return a list of parts");
    }
    Look look;
    const int count = lua_objlen(L, -1);
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, -1, i);
        if (!lua_istable(L, -1)) {
            machine.stop("a part of a look is not a table");
        }
        const std::optional<std::string> shape = read_text(L, "shape");
        if (shape == "model") {
            if (look.model) {
                machine.stop("a look has two models");
            }
            look.model = read_look_model(machine);
        } else if (shape == "box") {
            look.parts.push_back(read_look_box(machine));
        } else {
            machine.stop("a part of a look is not a box or a model");
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return look;
}

// Reads and removes what a `get_use_reach` function returned.
std::optional<float> read_use_reach(const script::Machine& machine) {
    lua_State* L = machine.get_state();
    if (!lua_isnoneornil(L, -1) && lua_type(L, -1) != LUA_TNUMBER) {
        machine.stop("a get_use_reach function does not return a number or nil");
    }
    const std::optional<float> reach =
        lua_isnil(L, -1) ? std::nullopt : std::optional(static_cast<float>(lua_tonumber(L, -1)));
    lua_pop(L, 1);
    return reach;
}

// Reads and removes what a `get_decay_time` function returned.
double read_decay_time(const script::Machine& machine) {
    lua_State* L = machine.get_state();
    if (lua_type(L, -1) != LUA_TNUMBER) {
        machine.stop("a get_decay_time function does not return a number");
    }
    const double seconds = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return seconds;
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
            return {.result = kUseReach, .read_values = {}, .read_motion = {}};
        }
        return ask<std::optional<float>>(*functions_.get_use_reach, values, read_use_reach);
    }

    [[nodiscard]] double get_decay_time(const Values& values) const override {
        return functions_.get_decay_time
                   ? ask<double>(*functions_.get_decay_time, values, read_decay_time).result
                   : kDecayTime;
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
        return ask<std::optional<Look>>(*functions_.get_look, values, read_look);
    }

    [[nodiscard]] Answer<std::vector<Animation>>
    get_animations(const Values& values, const Values& motion) const override {
        if (!functions_.get_animations) {
            return {};
        }
        return ask<std::vector<Animation>>(*functions_.get_animations, values, read_animations,
                                           &motion);
    }

    [[nodiscard]] const RequestTypes& get_request_types() const override {
        return functions_.requests;
    }

private:
    // Without a turn, even during one, so the script can only read the values.
    // `read` takes the result off the stack.
    template <typename T, typename Read>
    [[nodiscard]] Answer<T> ask(int function, const Values& values, Read read,
                                const Values* motion = nullptr) const {
        lua_State* L = vm_->state;
        ValueReader reader{.values = &values, .read_values = {}};
        ValueReader motion_reader{.values = motion, .read_values = {}};
        *vm_->object_reader.reader = &reader;
        *vm_->motion_reader.reader = motion != nullptr ? &motion_reader : nullptr;
        Turn* const outer = replace_turn(L, nullptr);
        lua_getref(L, function);
        lua_getref(L, vm_->object_reader.ref);
        lua_getref(L, vm_->motion_reader.ref);
        vm_->machine.call(2, 1);
        replace_turn(L, outer);
        *vm_->object_reader.reader = nullptr;
        *vm_->motion_reader.reader = nullptr;
        return {
            .result = read(vm_->machine),
            .read_values = std::move(reader.read_values),
            .read_motion = std::move(motion_reader.read_values),
        };
    }

    // Writes the value only when it changes, because there are many turns in a tick.
    void update_turn_seconds(const Turn& turn) const {
        if (vm_->turn_seconds == turn.get_seconds()) {
            return;
        }
        vm_->turn_seconds = turn.get_seconds();
        lua_State* L = vm_->state;
        lua_getref(L, vm_->sim_ref);
        lua_setreadonly(L, -1, 0);
        lua_pushnumber(L, vm_->turn_seconds);
        lua_setfield(L, -2, "turn_seconds");
        lua_setreadonly(L, -1, 1);
        lua_pop(L, 1);
    }

    void call(Turn& turn, int function, std::initializer_list<ObjectId> arguments) const {
        lua_State* L = vm_->state;
        update_turn_seconds(turn);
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
        vm_->machine.call(2 + static_cast<int>(arguments.size()), 0);
        replace_turn(L, outer);
    }

    std::shared_ptr<ScriptState> vm_;
    Functions functions_;
};

void add_functions(ScriptState& vm) {
    lua_State* L = vm.state;
    add_object_fields(L);
    const std::span<const ScriptFunction> functions = get_script_functions();
    lua_createtable(L, 0, static_cast<int>(functions.size()) + 1);
    for (const ScriptFunction& function : functions) {
        lua_pushcfunction(L, function.function, function.name);
        lua_setfield(L, -2, function.name);
    }
    lua_pushnumber(L, vm.turn_seconds);
    lua_setfield(L, -2, "turn_seconds");
    lua_setreadonly(L, -1, 1);
    vm.sim_ref = lua_ref(L, -1);
    lua_pop(L, 1);
    vm.object_reader = add_value_reader(L);
    vm.motion_reader = add_value_reader(L);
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
std::map<std::string, ValueType, std::less<>> read_value_types(const script::Machine& machine,
                                                               const std::string& what) {
    lua_State* L = machine.get_state();
    if (!lua_istable(L, -1)) {
        machine.stop(what + " is not a table");
    }
    std::map<std::string, ValueType, std::less<>> types;
    for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1)) {
        const std::string name = luaL_tolstring(L, -2, nullptr);
        const std::string_view type = luaL_tolstring(L, -2, nullptr);
        const auto* found =
            std::ranges::find(kValueTypes, type, &std::pair<std::string_view, ValueType>::first);
        if (found == kValueTypes.end() || name == "what" || name == "from") {
            machine.stop(std::format("{}.{} cannot be a {}", what, name, type));
        }
        types.emplace(name, found->second);
        lua_pop(L, 2);
    }
    return types;
}

// Loads and runs the script of a kind. `path` is from the game's folder.
Functions load_functions(const script::Machine& machine, const std::string& path) {
    const std::string script = path + ".luau";
    lua_State* L = machine.get_state();
    machine.run(path);
    if (!lua_istable(L, -1)) {
        machine.stop(script + " does not return a table");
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
        .get_decay_time = get_function("get_decay_time"),
        .get_look = get_function("get_look"),
        .get_animations = get_function("get_animations"),
        .requests = {},
    };
    lua_getfield(L, -1, "requests");
    if (lua_istable(L, -1)) {
        for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1)) {
            const std::string request = luaL_tolstring(L, -2, nullptr);
            lua_pop(L, 1);
            functions.requests.emplace(
                request,
                read_value_types(machine, std::format("{}: requests.{}", script, request)));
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
export type Part = Box | Model
export type Box = {
    shape: "box",
    -- In metres.
    size: vector,
    -- From the object's place, or zero. If the object has a body, x is the way
    -- that it faces, and otherwise east.
    middle: vector?,
    -- Red, green and blue, from 0 to 1.
    color: vector,
}

-- A model with bones, which `get_animations` moves. A look can have one, and only
-- that of an object with a body.
export type Model = {
    shape: "model",
    -- A binary glTF file under assets/.
    file: string,
    -- In metres, from its feet to its top.
    height: number,
    color: vector,
    attached: { Attached }?,
}

-- A box that goes along with a bone of a model, such as something in its hand.
export type Attached = {
    -- The bone's name in the model's file.
    bone: string,
    -- In metres, along the bone's own directions.
    size: vector,
    -- From the start of the bone, or zero.
    middle: vector?,
    color: vector,
}

-- A part of what a model plays. It fades from one to the next.
export type Animation = Clip | Steps
export type Clip = {
    -- Its name in the model's file.
    clip: string,
    -- The second of the clip where it starts, or zero.
    from: number?,
    -- How fast it plays, or 1. Half is 0.5.
    speed: number?,
    -- It stays at its end, instead of starting again. An object that is first seen
    -- with it is at the end already.
    once: boolean?,
    -- The second of the clip where it is now, to keep time with something.
    -- If this goes back, the clip starts again.
    at: number?,
    -- The name of a bone. Only this one and all that hang from it are moved.
    above: string?,
    -- How long it takes to fade in, in seconds, instead of the usual 0.12.
    fade: number?,
}
-- For walking and running. The clips must all start with the same foot.
export type Steps = {
    -- Slowest first. The speed is that of the feet in the clip, in metres a
    -- second at the file's own size. The clips are mixed and played so that the
    -- feet move as fast as the body.
    paces: { { clip: string, speed: number } },
}

-- How the body of an object moves.
export type Motion = {
    -- Along the ground, in metres a second. Against a wall it is zero.
    read speed: number,
    -- Up, in metres a second.
    read rise: number,
    read on_ground: boolean,
    -- How long it has been off the ground.
    read air_seconds: number,
    -- The world time of the object's last turn, to show how far something has gone.
    read world_time: number,
}

-- The simulation. A turn sees its own object's values and motion as they are
-- now, and all else as it was when the tick began. What it changes is applied
-- together when the tick ends, or not at all, but its body moves at once.
export type Sim = {
    -- The time that this turn covers, in seconds: since the object's last one.
    read turn_seconds: number,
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
    -- Returns how long the object lies there after someone puts it down, in
    -- seconds of world time. With `math.huge` it stays. Without this function,
    -- it is 10 minutes. An object can also set `self.decays_at` itself.
    get_decay_time: ((self: Carrying) -> number)?,
    -- Returns what the object looks like. Only the program that draws calls it.
    -- Without this function, only a marker shows the object.
    get_look: ((self: Carrying) -> Look)?,
    -- Returns what the model of the object's look plays. Each covers the ones before
    -- it. This depends on the motion too, so reading less of `motion` means fewer
    -- calls.
    get_animations: ((self: Carrying, motion: Motion) -> { Animation })?,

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
    const std::shared_ptr<ScriptState> vm = std::make_shared<ScriptState>(folder.parent_path());
    add_functions(*vm);
    for (const std::filesystem::path& file : files) {
        const std::string path = (folder.filename() / file.stem()).generic_string();
        kinds.emplace(file.stem().string(),
                      std::make_unique<ScriptedKind>(vm, load_functions(vm->machine, path)));
    }
    return kinds;
}

} // namespace sim
