#include "sim/scripts.h"

#include "sim/objects.h"
#include "sim/script_functions.h"

#include "logging/logging.h"
#include "lua.h"
#include "lualib.h"
#include "script/machine.h"
#include "script/reader.h"
#include "work/work.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <utility>

namespace sim {

namespace {

const logging::Tag kLog("sim.kinds");

struct ValueReader;

// The scripts that all kinds share, and the turn being taken.
struct ScriptState {
    explicit ScriptState(script::SharedCompiled scripts)
        : machine(kLog, std::move(scripts), {"@sim", "@dungeon"}), state(machine.get_state()) {}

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
    std::optional<int> get_body;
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

world::Vec3 read_vector(const script::Reader& reader) {
    const std::array<float, 3> parts = reader.read_parts();
    return {parts[0], parts[1], parts[2]};
}

// These read the field NAME of the table on top of the stack.
std::optional<float> read_float(const script::Reader& reader, const char* name) {
    return reader.read_optional_field(name,
                                      [&] { return static_cast<float>(reader.read_number()); });
}
std::optional<std::string> read_text(const script::Reader& reader, const char* name) {
    return reader.read_optional_field(name, [&] { return reader.read_text(); });
}
world::Vec3 read_vector(const script::Reader& reader, const char* name) {
    return reader.read_field(name, [&] { return read_vector(reader); });
}

// Each pace needs a higher speed than the last.
std::vector<Animation::Pace> read_paces(const script::Reader& reader) {
    std::vector<Animation::Pace> paces = reader.read_list([&] {
        return Animation::Pace{
            .clip = reader.read_field("clip", [&] { return reader.read_text(); }),
            .speed = static_cast<float>(
                reader.read_field("speed", [&] { return reader.read_number(); })),
        };
    });
    float last = 0.0F;
    for (const Animation::Pace& pace : paces) {
        if (pace.speed <= last) {
            reader.stop("needs a higher speed in each pace than in the last");
        }
        last = pace.speed;
    }
    return paces;
}

LookPart read_look_box(const script::Reader& reader) {
    return {
        .is_round = false,
        .size = read_vector(reader, "size"),
        .middle = reader.read_optional_field("middle", [&] { return read_vector(reader); })
                      .value_or(world::Vec3()),
        .color = read_vector(reader, "color"),
    };
}

LookPart read_look_ball(const script::Reader& reader) {
    const auto across =
        static_cast<float>(reader.read_field("radius", [&] { return reader.read_number(); }) * 2.0);
    return {
        .is_round = true,
        .size = {across, across, across},
        .middle = reader.read_optional_field("middle", [&] { return read_vector(reader); })
                      .value_or(world::Vec3()),
        .color = read_vector(reader, "color"),
    };
}

LookModel read_look_model(const script::Reader& reader) {
    const auto read_attached = [&] {
        return reader.read_list([&] {
            return LookModel::Attached{
                .bone = reader.read_field("bone", [&] { return reader.read_text(); }),
                .box = read_look_box(reader),
            };
        });
    };
    return {
        .file = reader.read_field("file", [&] { return reader.read_text(); }),
        .height =
            static_cast<float>(reader.read_field("height", [&] { return reader.read_number(); })),
        .color = read_vector(reader, "color"),
        .attached = reader.read_optional_field("attached", read_attached)
                        .value_or(std::vector<LookModel::Attached>()),
    };
}

Animation read_animation(const script::Reader& reader) {
    Animation animation{
        .clip = read_text(reader, "clip").value_or(std::string()),
        .from = read_float(reader, "from").value_or(0.0F),
        .speed = read_float(reader, "speed").value_or(1.0F),
        .once = reader.read_optional_field("once", [&] { return reader.read_boolean(); })
                    .value_or(false),
        .at = read_float(reader, "at"),
        .above = read_text(reader, "above").value_or(std::string()),
        .fade = read_float(reader, "fade"),
        .paces = reader.read_optional_field("paces", [&] { return read_paces(reader); })
                     .value_or(std::vector<Animation::Pace>()),
    };
    if (animation.clip.empty() == animation.paces.empty()) {
        reader.stop("needs either a clip or paces");
    }
    return animation;
}

std::vector<Animation> read_animations(const script::Reader& reader) {
    return reader.read_list([&] { return read_animation(reader); });
}

Look read_look(const script::Reader& reader) {
    Look look;
    static_cast<void>(reader.read_list([&] {
        const std::string shape = reader.read_field("shape", [&] { return reader.read_text(); });
        if (shape == "model" && !look.model) {
            look.model = read_look_model(reader);
        } else if (shape == "box") {
            look.parts.push_back(read_look_box(reader));
        } else if (shape == "sphere") {
            look.parts.push_back(read_look_ball(reader));
        } else {
            reader.stop(look.model ? "is a second model" : "is not a box, a sphere or a model");
        }
        return shape;
    }));
    return look;
}

void check_body_reach(const script::Reader& reader, float reach, float furthest) {
    // Also false for a NaN.
    if (!(reach <= furthest)) {
        reader.stop(
            std::format("reaches over {} m from its position", static_cast<double>(furthest)));
    }
}

float get_length(world::Vec3 offset) {
    return std::hypot(offset.x, offset.y, offset.z);
}

// The ground near a body that moves goes far enough for the first. Bodies look for still ones
// in the columns beside theirs.
constexpr float kFurthestMoving = 8.0F; // metres
constexpr float kFurthestStill = 64.0F;

world::Vec3 read_middle(const script::Reader& reader) {
    return reader.read_optional_field("middle", [&] { return read_vector(reader); })
        .value_or(world::Vec3());
}

// Reads a number that may not be below zero, or NaN.
float read_amount(const script::Reader& reader, const char* name, std::optional<float> usual) {
    const std::optional<float> amount = read_float(reader, name);
    if (!amount && !usual) {
        reader.stop(std::format("needs a {}", name));
    }
    const float value = amount.value_or(usual.value_or(0.0F));
    // Also true for a NaN.
    if (std::clamp(value, 0.0F, 1.0e9F) != value) {
        reader.stop(std::format("has an unsuitable {}", name));
    }
    return value;
}

BodyShape read_body_shape(const script::Reader& reader, float furthest) {
    const std::string shape = reader.read_field("shape", [&] { return reader.read_text(); });
    if (shape == "sphere") {
        const Sphere sphere{
            .radius = read_amount(reader, "radius", std::nullopt),
            .middle = read_middle(reader),
        };
        check_body_reach(reader, get_length(sphere.middle) + sphere.radius, furthest);
        return sphere;
    }
    if (shape == "capsule") {
        const Capsule capsule{
            .from = read_vector(reader, "from"),
            .to = read_vector(reader, "to"),
            .radius = read_amount(reader, "radius", std::nullopt),
        };
        check_body_reach(
            reader, std::max(get_length(capsule.from), get_length(capsule.to)) + capsule.radius,
            furthest);
        return capsule;
    }
    if (shape != "box") {
        reader.stop("is not a sphere, a capsule or a box");
    }
    const BodyBox box{.size = read_vector(reader, "size"), .middle = read_middle(reader)};
    if (std::min({box.size.x, box.size.y, box.size.z}) <= 0.0F) {
        reader.stop("needs a size above 0 each way");
    }
    check_body_reach(reader, get_length(box.middle) + (get_length(box.size) * 0.5F), furthest);
    return box;
}

Motion read_motion(const script::Reader& reader) {
    const std::string motion = read_text(reader, "motion").value_or("still");
    if (motion == "dynamic") {
        return Motion::Dynamic;
    }
    if (motion == "driven") {
        return Motion::Driven;
    }
    if (motion != "still") {
        reader.stop("has a motion that is not still, driven or dynamic");
    }
    return Motion::Still;
}

std::optional<BodyDescription> read_body(const script::Reader& reader, bool is_player) {
    if (reader.is_nil()) {
        return std::nullopt;
    }
    const auto read_choice = [&](const char* name, bool usual) {
        return reader.read_optional_field(name, [&] { return reader.read_boolean(); })
            .value_or(usual);
    };
    const Motion motion = read_motion(reader);
    if (is_player && motion == Motion::Still) {
        reader.stop("stands still, but a player's character has to move");
    }
    const bool is_dynamic = motion == Motion::Dynamic;
    const BodyDescription body{
        .shape =
            read_body_shape(reader, motion == Motion::Still ? kFurthestStill : kFurthestMoving),
        .motion = motion,
        .mass = read_amount(reader, "mass", is_dynamic ? std::nullopt : std::optional(1.0F)),
        .friction = read_amount(reader, "friction", 0.5F),
        .bounce = read_amount(reader, "bounce", 0.0F),
        .gravity = read_amount(reader, "gravity", 1.0F),
        .locks_rotation = read_choice("locks_rotation", false),
        .is_solid = read_choice("solid", true),
    };
    if (is_dynamic && body.mass <= 0.0F) {
        reader.stop("needs a mass above 0");
    }
    if (body.bounce > 1.0F) {
        reader.stop("has a bounce above 1");
    }
    return body;
}

std::optional<float> read_use_reach(const script::Reader& reader) {
    return reader.is_nil() ? std::nullopt : std::optional(static_cast<float>(reader.read_number()));
}

double read_decay_time(const script::Reader& reader) {
    return reader.read_number();
}

// In metres, for a kind that has a `use` function but does not say.
constexpr float kUseReach = 1.75F;

struct ScriptLane;

// The scripts of all kinds, loaded once for each thread that takes turns, because a
// machine runs one script at a time. Any will do, as scripts cannot keep anything.
struct ScriptLanes {
    ScriptLanes(script::SharedCompiled scripts_, std::vector<std::string> paths_);
    ~ScriptLanes();
    ScriptLanes(const ScriptLanes&) = delete;
    ScriptLanes& operator=(const ScriptLanes&) = delete;
    ScriptLanes(ScriptLanes&&) = delete;
    ScriptLanes& operator=(ScriptLanes&&) = delete;

    // Returns the machine of the calling thread, which is made when first needed.
    [[nodiscard]] ScriptLane& get_own();

    script::SharedCompiled scripts;
    // The script of each kind.
    std::vector<std::string> paths;
    std::array<std::unique_ptr<ScriptLane>, work::kMaxLanes> lanes;
};

class ScriptedKind final : public Kind {
public:
    // `index` is its place in the lanes' lists of functions.
    ScriptedKind(std::shared_ptr<ScriptLanes> lanes, std::size_t index);

    void step(Turn& turn) const override {
        ScriptState& vm = get_vm();
        if (const Functions& functions = get_functions(); functions.step) {
            call(vm, turn, *functions.step, {});
        }
    }

    [[nodiscard]] Answer<std::optional<float>> get_use_reach(const Values& values) const override {
        const Functions& functions = get_functions();
        if (!functions.use) {
            return {};
        }
        if (!functions.get_use_reach) {
            return {.result = kUseReach, .read_values = {}, .read_motion = {}};
        }
        return ask<std::optional<float>>("get_use_reach", *functions.get_use_reach, values,
                                         read_use_reach);
    }

    [[nodiscard]] bool can_have_body() const override {
        return get_functions().get_body.has_value();
    }

    [[nodiscard]] Answer<std::optional<BodyDescription>>
    get_body(const Values& values) const override {
        const Functions& functions = get_functions();
        if (!functions.get_body) {
            return {};
        }
        return ask<std::optional<BodyDescription>>(
            "get_body", *functions.get_body, values, [this](const script::Reader& reader) {
                return read_body(reader, get_path().ends_with("/" + std::string(kCharacterKind)));
            });
    }

    [[nodiscard]] double get_decay_time(const Values& values) const override {
        const Functions& functions = get_functions();
        return functions.get_decay_time ? ask<double>("get_decay_time", *functions.get_decay_time,
                                                      values, read_decay_time)
                                              .result
                                        : kDecayTime;
    }

    void use(Turn& turn, ObjectId character, ObjectId with) const override {
        ScriptState& vm = get_vm();
        if (const Functions& functions = get_functions(); functions.use) {
            call(vm, turn, *functions.use, {character, with});
        }
    }

    [[nodiscard]] Answer<std::optional<Look>> get_look(const Values& values) const override {
        const Functions& functions = get_functions();
        if (!functions.get_look) {
            return {};
        }
        return ask<std::optional<Look>>("get_look", *functions.get_look, values, read_look);
    }

    [[nodiscard]] Answer<std::vector<Animation>>
    get_animations(const Values& values, const Values& motion) const override {
        const Functions& functions = get_functions();
        if (!functions.get_animations) {
            return {};
        }
        return ask<std::vector<Animation>>("get_animations", *functions.get_animations, values,
                                           read_animations, &motion);
    }

    [[nodiscard]] const RequestTypes& get_request_types() const override {
        return requests_;
    }

private:
    // These two are the calling thread's own.
    [[nodiscard]] ScriptState& get_vm() const;
    [[nodiscard]] const Functions& get_functions() const;
    [[nodiscard]] const std::string& get_path() const {
        return lanes_->paths[index_];
    }

    // Without a turn, even during one, so the script can only read the values.
    template <typename T, typename Read>
    [[nodiscard]] Answer<T> ask(const char* name, int function, const Values& values, Read read,
                                const Values* motion = nullptr) const {
        const ScriptState& vm = get_vm();
        lua_State* L = vm.state;
        ValueReader reader{.values = &values, .read_values = {}};
        ValueReader motion_reader{.values = motion, .read_values = {}};
        *vm.object_reader.reader = &reader;
        *vm.motion_reader.reader = motion != nullptr ? &motion_reader : nullptr;
        Turn* const outer = replace_turn(L, nullptr);
        lua_getref(L, function);
        lua_getref(L, vm.object_reader.ref);
        lua_getref(L, vm.motion_reader.ref);
        vm.machine.call(2, 1);
        replace_turn(L, outer);
        *vm.object_reader.reader = nullptr;
        *vm.motion_reader.reader = nullptr;
        T result = read(script::Reader(vm.machine, get_path(), name));
        lua_pop(L, 1);
        return {
            .result = std::move(result),
            .read_values = std::move(reader.read_values),
            .read_motion = std::move(motion_reader.read_values),
        };
    }

    // Writes the value only when it changes, because there are many turns in a tick.
    static void update_turn_seconds(ScriptState& vm, const Turn& turn) {
        if (vm.turn_seconds == turn.get_seconds()) {
            return;
        }
        vm.turn_seconds = turn.get_seconds();
        lua_State* L = vm.state;
        lua_getref(L, vm.sim_ref);
        lua_setreadonly(L, -1, 0);
        lua_pushnumber(L, vm.turn_seconds);
        lua_setfield(L, -2, "turn_seconds");
        lua_setreadonly(L, -1, 1);
        lua_pop(L, 1);
    }

    static void call(ScriptState& vm, Turn& turn, int function,
                     std::initializer_list<ObjectId> arguments) {
        lua_State* L = vm.state;
        update_turn_seconds(vm, turn);
        // One turn can start another, by using an object.
        Turn* const outer = replace_turn(L, &turn);
        lua_getref(L, function);
        push_object(L, turn.get_self());
        lua_getref(L, vm.sim_ref);
        for (const ObjectId argument : arguments) {
            if (argument) {
                push_object(L, argument);
            } else {
                lua_pushnil(L);
            }
        }
        vm.machine.call(2 + static_cast<int>(arguments.size()), 0);
        replace_turn(L, outer);
    }

    std::shared_ptr<ScriptLanes> lanes_;
    std::size_t index_;
    // The same in every lane.
    RequestTypes requests_;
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

// Loads and runs the script of a kind.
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
        .get_body = get_function("get_body"),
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

// One thread's machine, with the functions of every kind in the order of the paths.
struct ScriptLane {
    ScriptLane(const script::SharedCompiled& scripts, const std::vector<std::string>& paths)
        : vm(scripts) {
        add_functions(vm);
        for (const std::string& path : paths) {
            functions.push_back(load_functions(vm.machine, path));
        }
    }

    ScriptState vm;
    std::vector<Functions> functions;
};

ScriptLanes::ScriptLanes(script::SharedCompiled scripts_, std::vector<std::string> paths_)
    : scripts(std::move(scripts_)), paths(std::move(paths_)) {}
ScriptLanes::~ScriptLanes() = default;

ScriptLane& ScriptLanes::get_own() {
    std::unique_ptr<ScriptLane>& lane = lanes.at(work::get_lane());
    if (!lane) {
        lane = std::make_unique<ScriptLane>(scripts, paths);
    }
    return *lane;
}

ScriptedKind::ScriptedKind(std::shared_ptr<ScriptLanes> lanes, std::size_t index)
    : lanes_(std::move(lanes)), index_(index), requests_(get_functions().requests) {}

ScriptState& ScriptedKind::get_vm() const {
    return lanes_->get_own().vm;
}

const Functions& ScriptedKind::get_functions() const {
    return lanes_->get_own().functions[index_];
}

} // namespace

std::string get_script_types() {
    std::string types = R"(--!strict
-- The types that the scripts of kinds use, from require("@sim").
-- `ersatsz-luaucheck --write` generates this file from src/sim/scripts.cpp, so
-- make changes there. docs/simulation.md explains objects and turns.

-- A position in the world. Scripts can pass it on but not look inside: the
-- field does not exist, and only keeps other tables from being accepted.
export type Position = { read __position: true }

-- How something is turned, in all three directions. Scripts can pass it on but not look
-- inside. `sim:make_orientation` makes one, and `sim:rotate` uses it.
export type Orientation = { read __orientation: true }

-- Any object or character.
export type Handle = {
    read kind: string,
    -- Whoever holds it, or nil if it lies in the world.
    read owner: Object?,
    -- In metres per second.
    read velocity: vector,
    -- Around each direction of the world, in radians per second.
    read angular_velocity: vector,
    -- The way it points, one metre long. `sim:set_orientation` changes it.
    read forward: vector,
}

-- Another object. Its values can be read by name, and are nil if it does not
-- have them. They depend on its kind, so they are not type-checked. Only its
-- own turn can set them.
export type Object = {
    read kind: string,
    read owner: Object?,
    read velocity: vector,
    read angular_velocity: vector,
    read forward: vector,
    read [string]: any,
}

-- The object whose turn it is, with the values of its kind.
export type Self<Carrying = {}> = Handle & Carrying

-- The values that objects and messages can have.
export type Value = boolean | number | string | vector | Handle | Position | Orientation
export type Values = { [string]: Value? }

-- A position to lie at, or an object or character to hold it.
export type Where = Position | Handle

-- A message, with its values by name. They are not type-checked.
export type Message = { read what: string, read from: Object?, read [string]: any }

-- The values of a request, each with the name of its type.
export type RequestValues = {
    [string]: "boolean" | "number" | "string" | "vector" | "object",
}

-- What to draw for an object, as a list of parts. They are in its own directions: x is
-- forward, y up and z to the right, and its orientation turns them.
export type Look = { Part }
export type Part = Box | Sphere | Model
export type Box = {
    shape: "box",
    -- In metres.
    size: vector,
    -- From the object's position to the middle of the box, or zero.
    middle: vector?,
    -- Red, green and blue, from 0 to 1.
    color: vector,
}

export type Sphere = { shape: "sphere", radius: number, middle: vector?, color: vector }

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

-- The body of an object, in metres. Like a look, its shape is in the object's own directions,
-- and the object's orientation turns it. Offsets are from the object's position.
export type Body = {
    -- A sphere needs a `radius`. A box needs a `size`. A capsule needs a `radius`, and goes
    -- around the line between the offsets `from` and `to`.
    shape: "sphere" | "capsule" | "box",
    radius: number?,
    size: vector?,
    from: vector?,
    to: vector?,
    -- The offset to the middle of a sphere or a box, or zero.
    middle: vector?,
    -- "still" is as solid as a wall, and stays where the object is put. "driven" goes at the
    -- velocity that its script sets, whatever is in the way, and carries what stands on it.
    -- "dynamic" is moved by forces and by what it hits. Without one, it is still.
    motion: ("still" | "driven" | "dynamic")?,
    -- In kilograms. A dynamic body needs one.
    mass: number?,
    -- From 0, which slides forever, or 0.5.
    friction: number?,
    -- The share of the speed that is left after hitting something, or 0.
    bounce: number?,
    -- How much gravity pulls a dynamic body: 1 is 9.8 metres a second squared.
    gravity: number?,
    -- Nothing but `sim:set_orientation` turns it.
    locks_rotation: boolean?,
    -- With false, it goes through everything, and attacks miss it.
    solid: boolean?,
}

-- What a body touched on one other object since the last turn.
export type Contact = {
    -- Nil for the ground.
    read object: Object?,
    read position: Position,
    -- How hard the other pushed this body, in kg m/s. It is an estimate.
    read impulse: vector,
    -- How fast the other and this body moved there, just before.
    read velocity: vector,
    read own_velocity: vector,
    -- That of the other, or nil if nothing can push it.
    read mass: number?,
}

-- What `sim:cast` found.
export type Hit = {
    -- How far the ball got, in metres.
    read distance: number,
    -- Points from what was hit to the ball.
    read normal: vector,
    -- Where the ball touches it.
    read position: Position,
    -- How fast that moves there.
    read velocity: vector,
    -- Nil for the ground.
    read object: Object?,
    -- Nil if nothing can push it.
    read mass: number?,
}

-- How the body of an object moves.
export type Motion = {
    -- Along the ground, in metres a second. Against a wall it is zero.
    read speed: number,
    -- Up, in metres a second.
    read rise: number,
    -- The world time of the object's last turn in seconds, to show how far something has gone.
    read world_time: number,
}

-- The simulation. A turn sees its own object's values as they are now, and all else
-- as it was when the tick began. What it changes is applied together when all turns
-- are over, or not at all. Bodies move after that.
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
    -- Returns the object's body, or nil for none. Others bump into it, and attacks can hit
    -- it. When the answer changes, the body is the new one from the next tick.
    get_body: ((self: Carrying) -> Body?)?,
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

Kinds load_kinds(const script::SharedScripts& scripts, script::Version version) {
    constexpr std::string_view kFolder = "kinds/";
    Kinds kinds;
    kinds.version = version;
    std::vector<std::string> paths;
    for (const std::string& path : *scripts | std::views::keys) {
        // The folders in it have what the kinds share.
        if (path.starts_with(kFolder) && path.rfind('/') + 1 == kFolder.size()) {
            paths.push_back(path);
        }
    }
    const auto lanes = std::make_shared<ScriptLanes>(
        std::make_shared<const script::CompiledScripts>(scripts), paths);
    for (const auto& [index, path] : std::views::enumerate(paths)) {
        kinds.by_name.emplace(
            path.substr(kFolder.size()),
            std::make_unique<ScriptedKind>(lanes, static_cast<std::size_t>(index)));
    }
    if (kinds.by_name.empty()) {
        logging::log_warning(kLog, "there are no kinds of object, so objects will do nothing");
    }
    return kinds;
}

} // namespace sim
