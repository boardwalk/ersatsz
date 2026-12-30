#include "sim/script_functions.h"

#include "lualib.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>

namespace sim {

void push_object(lua_State* L, ObjectId id) {
    // NOLINTNEXTLINE(performance-no-int-to-ptr): the id is carried, not pointed at.
    lua_pushlightuserdata(L, reinterpret_cast<void*>(static_cast<std::uintptr_t>(id.value)));
}

Turn* replace_turn(lua_State* L, Turn* turn) {
    lua_State* main = lua_mainthread(L);
    auto* const before = static_cast<Turn*>(lua_getthreaddata(main));
    lua_setthreaddata(main, turn);
    return before;
}

namespace {

constexpr int kPositionTag = 1;
constexpr int kOrientationTag = 2;

} // namespace

namespace {

struct ValuePusher {
    lua_State* L;

    void operator()(std::monostate /*nothing*/) const {
        lua_pushnil(L);
    }
    void operator()(bool boolean) const {
        lua_pushboolean(L, boolean ? 1 : 0);
    }
    void operator()(double number) const {
        lua_pushnumber(L, number);
    }
    void operator()(const std::string& text) const {
        lua_pushlstring(L, text.data(), text.size());
    }
    void operator()(const world::Vec3& metres) const {
        lua_pushvector(L, metres.x, metres.y, metres.z);
    }
    void operator()(ObjectId object) const {
        push_object(L, object);
    }
    void operator()(const world::Position& position) const {
        void* memory = lua_newuserdatatagged(L, sizeof(world::Position), kPositionTag);
        new (memory) world::Position(position);
    }
    void operator()(const world::Orientation& orientation) const {
        void* memory = lua_newuserdatatagged(L, sizeof(world::Orientation), kOrientationTag);
        new (memory) world::Orientation(orientation);
    }
};

} // namespace

void push_value(lua_State* L, const Value& value) {
    std::visit(ValuePusher{L}, value);
}

ObjectId get_object(lua_State* L, int index) {
    luaL_checktype(L, index, LUA_TLIGHTUSERDATA);
    return {reinterpret_cast<std::uintptr_t>(lua_tolightuserdata(L, index))};
}

namespace {

Turn& get_turn(lua_State* L) {
    // Coroutines have their own state, so look in the main one.
    auto* turn = static_cast<Turn*>(lua_getthreaddata(lua_mainthread(L)));
    if (turn == nullptr) {
        luaL_error(L, "only the step and use functions of a kind can do this");
    }
    return *turn;
}

// These two stop a script that passes a number that is no number, or an endless one. The
// physics engine would crash, or an object end up anywhere, with nothing to say why.
float get_number(lua_State* L, int index) {
    const double number = luaL_checknumber(L, index);
    if (!(std::abs(number) <= static_cast<double>(world::kLongestOffset))) {
        luaL_error(L, "argument %d is not a usable number: %f", index - 1, number);
    }
    return static_cast<float>(number);
}

world::Vec3 get_vector(lua_State* L, int index) {
    const float* parts = luaL_checkvector(L, index);
    const world::Vec3 vector(parts[0], parts[1], parts[2]); // NOLINT(*-pointer-arithmetic)
    if (!world::is_usable(vector)) {
        luaL_error(L, "a vector is not usable: (%f, %f, %f)", static_cast<double>(vector.x),
                   static_cast<double>(vector.y), static_cast<double>(vector.z));
    }
    return vector;
}

float get_radius(lua_State* L, int index) {
    const float radius = get_number(L, index);
    if (radius <= 0.0F) {
        luaL_error(L, "a radius must be above 0");
    }
    return radius;
}

Value get_value(lua_State* L, int index) {
    switch (lua_type(L, index)) {
    case LUA_TNIL:
        return {};
    case LUA_TBOOLEAN:
        return lua_toboolean(L, index) != 0;
    case LUA_TNUMBER:
        // An endless one is a time that never comes.
        if (std::isnan(lua_tonumber(L, index))) {
            luaL_error(L, "a value is not a number (NaN)");
        }
        return lua_tonumber(L, index);
    case LUA_TSTRING: {
        std::size_t size = 0;
        const char* text = lua_tolstring(L, index, &size);
        return std::string(text, size);
    }
    case LUA_TVECTOR:
        return get_vector(L, index);
    case LUA_TLIGHTUSERDATA:
        return get_object(L, index);
    case LUA_TUSERDATA:
        if (const void* position = lua_touserdatatagged(L, index, kPositionTag)) {
            return *static_cast<const world::Position*>(position);
        }
        if (const void* orientation = lua_touserdatatagged(L, index, kOrientationTag)) {
            return *static_cast<const world::Orientation*>(orientation);
        }
        break;
    default:
        break;
    }
    luaL_error(L, "a value must be a boolean, number, string, vector, object, position or "
                  "orientation");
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

// The fields of an object that are not values.
bool is_own_field(std::string_view name) {
    return name == "kind" || name == "velocity" || name == "owner" || name == "forward" ||
           name == "angular_velocity";
}

// object.NAME
int read_object_field(lua_State* L) {
    const Turn& turn = get_turn(L);
    const ObjectId id = get_object(L, 1);
    const std::string_view name = luaL_checkstring(L, 2);
    if (is_own_field(name)) {
        const std::optional<ObjectInfo> info = turn.find_object(id);
        if (!info || (name == "owner" && !info->owner)) {
            lua_pushnil(L);
        } else if (name == "kind") {
            lua_pushlstring(L, info->kind.data(), info->kind.size());
        } else if (name == "owner") {
            push_object(L, info->owner);
        } else {
            world::Vec3 vector = info->velocity;
            if (name == "forward") {
                vector = world::get_forward(info->orientation);
            } else if (name == "angular_velocity") {
                vector = info->angular_velocity;
            }
            lua_pushvector(L, vector.x, vector.y, vector.z);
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
    if (is_own_field(field)) {
        luaL_error(L, "an object's %s cannot be set like a value", name);
    }
    if (id != turn.get_self()) {
        luaL_error(L, "only an object's own turn can set its %s; send it a message", name);
    }
    turn.set_value(field, get_value(L, 3));
    return 0;
}

int format_object(lua_State* L) {
    const std::string digits = std::to_string(get_object(L, 1).value);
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
    if (const void* position = lua_touserdatatagged(L, index, kPositionTag)) {
        return *static_cast<const world::Position*>(position);
    }
    luaL_error(L, "expected a position, or an object that will hold it");
}

void push_objects(lua_State* L, const std::vector<ObjectId>& ids) {
    lua_createtable(L, static_cast<int>(ids.size()), 0);
    for (const auto [index, id] : std::views::enumerate(ids)) {
        push_object(L, id);
        lua_rawseti(L, -2, static_cast<int>(index) + 1);
    }
}

// sim:find_near(self, metres)
int find_near(lua_State* L) {
    const Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    const std::vector<ObjectId> ids = turn.find_near(get_number(L, 3));
    push_objects(L, ids);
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
    push_objects(L, ids);
    return 1;
}

void push_messages(lua_State* L, const std::vector<Message>& messages) {
    lua_createtable(L, static_cast<int>(messages.size()), 0);
    for (const auto& [index, message] : std::views::enumerate(messages)) {
        lua_createtable(L, 0, static_cast<int>(message.values.size()) + 2);
        for (const auto& [name, value] : message.values) {
            push_value(L, value);
            lua_setfield(L, -2, name.c_str());
        }
        lua_pushlstring(L, message.name.data(), message.name.size());
        lua_setfield(L, -2, "what");
        // Set even to nil, so that no value can pass for the sender.
        push_value(L, message.from ? Value(message.from) : Value());
        lua_setfield(L, -2, "from");
        lua_rawseti(L, -2, static_cast<int>(index) + 1);
    }
}

// sim:get_messages(self)
int get_messages(lua_State* L) {
    const Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    push_messages(L, turn.get_messages());
    return 1;
}

// sim:get_requests(self)
int get_requests(lua_State* L) {
    const Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    push_messages(L, turn.get_requests());
    return 1;
}

void push_truth(lua_State* L, bool truth) {
    lua_pushboolean(L, truth ? 1 : 0);
}

void push_vector(lua_State* L, world::Vec3 vector) {
    lua_pushvector(L, vector.x, vector.y, vector.z);
}

const world::Position& get_position(lua_State* L, int index) {
    const void* position = lua_touserdatatagged(L, index, kPositionTag);
    if (position == nullptr) {
        luaL_error(L, "expected a position");
    }
    return *static_cast<const world::Position*>(position);
}

world::Orientation get_orientation(lua_State* L, int index) {
    const void* orientation = lua_touserdatatagged(L, index, kOrientationTag);
    if (orientation == nullptr) {
        luaL_error(L, "expected an orientation");
    }
    return *static_cast<const world::Orientation*>(orientation);
}

// The controls of the character whose turn it is. Other objects have none.
const Controls& get_controls(lua_State* L) {
    static const Controls none;
    const Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    const Controls* controls = turn.get_controls();
    return controls != nullptr ? *controls : none;
}

// sim:get_control(self, name)
int get_control_value(lua_State* L) {
    push_vector(L, get_control(get_controls(L).now, luaL_checkstring(L, 3)));
    return 1;
}

// sim:is_held(self, name)
int check_control_held(lua_State* L) {
    push_truth(L, find_control(get_controls(L).now, luaL_checkstring(L, 3)) != nullptr);
    return 1;
}

// sim:is_pressed(self, name)
int check_control_pressed(lua_State* L) {
    const Controls& controls = get_controls(L);
    const char* name = luaL_checkstring(L, 3);
    push_truth(L, find_control(controls.now, name) != nullptr &&
                      !std::ranges::binary_search(controls.held_before, name));
    return 1;
}

// sim:has_body(self)
int check_body(lua_State* L) {
    Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    push_truth(L, turn.get_body() != nullptr);
    return 1;
}

// The body of the object whose turn it is, which must be the second argument.
Body& get_body(lua_State* L) {
    Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    Body* body = turn.get_body();
    if (body == nullptr) {
        luaL_error(L, "this object has no body that can move; ask with sim:has_body");
    }
    return *body;
}

// sim:set_velocity(self, velocity)
int set_body_velocity(lua_State* L) {
    get_body(L).set_velocity(get_vector(L, 3));
    return 0;
}

// sim:set_angular_velocity(self, velocity)
int set_body_angular_velocity(lua_State* L) {
    get_body(L).set_angular_velocity(get_vector(L, 3));
    return 0;
}

// sim:push(object, impulse, at)
int push_body(lua_State* L) {
    get_turn(L).push(get_object(L, 2), get_vector(L, 3),
                     lua_isnoneornil(L, 4) ? std::nullopt : std::optional(get_position(L, 4)));
    return 0;
}

// Sets a field of the table on top of the stack.
void set_field(lua_State* L, const char* name, const Value& value) {
    push_value(L, value);
    lua_setfield(L, -2, name);
}

// sim:get_contacts(self)
int get_contacts(lua_State* L) {
    const Body& body = get_body(L);
    const world::Position position = body.get_position();
    const std::vector<Touch>& touches = body.get_touches();
    lua_createtable(L, static_cast<int>(touches.size()), 0);
    for (const auto& [index, touch] : std::views::enumerate(touches)) {
        lua_createtable(L, 0, 6);
        set_field(L, "object", touch.other ? Value(touch.other) : Value());
        set_field(L, "position", world::normalize(world::add_offset(position, touch.offset)));
        set_field(L, "impulse", touch.impulse);
        set_field(L, "velocity", touch.velocity);
        set_field(L, "own_velocity", touch.own_velocity);
        set_field(L, "mass", touch.mass > 0.0F ? Value(static_cast<double>(touch.mass)) : Value());
        lua_rawseti(L, -2, static_cast<int>(index) + 1);
    }
    return 1;
}

// sim:cast(self, from, offset, radius, lightest)
int cast_ball(lua_State* L) {
    const world::Position& from = get_position(L, 3);
    const float radius = lua_isnoneornil(L, 5) ? 0.0F : get_radius(L, 5);
    const std::optional<CastHit> hit = get_body(L).cast(
        from, get_vector(L, 4), radius, lua_isnoneornil(L, 6) ? 0.0F : get_number(L, 6));
    if (!hit) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 6);
    set_field(L, "mass", hit->mass > 0.0F ? Value(static_cast<double>(hit->mass)) : Value());
    set_field(L, "distance", static_cast<double>(hit->distance));
    set_field(L, "normal", hit->normal);
    set_field(L, "position", world::normalize(world::add_offset(from, hit->point)));
    set_field(L, "velocity", hit->velocity);
    set_field(L, "object", hit->object ? Value(hit->object) : Value());
    return 1;
}

// sim:has_fallen(self)
int check_body_fallen(lua_State* L) {
    push_truth(L, get_body(L).has_fallen());
    return 1;
}

// sim:set_position(self, position)
int set_body_position(lua_State* L) {
    get_body(L).set_position(get_position(L, 3));
    return 0;
}

// sim:travel(self, position)
int travel(lua_State* L) {
    get_body(L).travel(get_position(L, 3));
    return 0;
}

// sim:get_position(object)
int get_object_position(lua_State* L) {
    const Turn& turn = get_turn(L);
    if (const std::optional<ObjectInfo> info = turn.find_object(get_object(L, 2))) {
        push_value(L, info->position);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

// sim:get_orientation(object)
int get_object_orientation(lua_State* L) {
    const std::optional<ObjectInfo> info = get_turn(L).find_object(get_object(L, 2));
    push_value(L, info ? info->orientation : world::Orientation());
    return 1;
}

// sim:set_orientation(self, orientation)
int set_object_orientation(lua_State* L) {
    Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    turn.set_orientation(get_orientation(L, 3));
    return 0;
}

// sim:make_orientation(yaw, pitch, roll)
int make_orientation(lua_State* L) {
    const auto read_angle = [L](int index) {
        return lua_isnoneornil(L, index) ? 0.0F : get_number(L, index);
    };
    push_value(L, world::make_orientation(read_angle(2), read_angle(3), read_angle(4)));
    return 1;
}

// sim:make_orientation_along(way)
int make_orientation_along(lua_State* L) {
    push_value(L, world::make_orientation_along(get_vector(L, 2)));
    return 1;
}

// sim:rotate_orientation(orientation, by)
int rotate_orientation(lua_State* L) {
    push_value(L, get_orientation(L, 3) * get_orientation(L, 2));
    return 1;
}

// sim:rotate(orientation, vector)
int rotate_vector(lua_State* L) {
    push_vector(L, world::rotate(get_orientation(L, 2), get_vector(L, 3)));
    return 1;
}

// sim:rotate_back(orientation, vector)
int rotate_vector_back(lua_State* L) {
    push_vector(L, world::rotate_back(get_orientation(L, 2), get_vector(L, 3)));
    return 1;
}

// sim:add_offset(position, offset)
int add_position_offset(lua_State* L) {
    push_value(L, world::normalize(world::add_offset(get_position(L, 2), get_vector(L, 3))));
    return 1;
}

// sim:get_position_offset(from, to)
int get_position_offset(lua_State* L) {
    push_vector(L, world::get_offset(get_position(L, 2), get_position(L, 3)));
    return 1;
}

// sim:get_world_time()
int get_world_time(lua_State* L) {
    lua_pushnumber(L, get_turn(L).get_world_time());
    return 1;
}

// sim:get_seconds_since(moment)
int get_seconds_since(lua_State* L) {
    const double now = get_turn(L).get_world_time();
    lua_pushnumber(L, std::round((now - luaL_checknumber(L, 2)) * 1.0e6) / 1.0e6);
    return 1;
}

// sim:find_ground(self, position, reach)
int find_ground(lua_State* L) {
    const std::optional<world::Position> ground =
        get_body(L).find_ground(get_position(L, 3), get_number(L, 4));
    push_value(L, ground ? Value(world::normalize(*ground)) : Value());
    return 1;
}

// sim:measure_clear(self, position, offset, radius)
int measure_clear(lua_State* L) {
    lua_pushnumber(L, static_cast<double>(get_body(L).measure_clear_distance(
                          get_position(L, 3), get_vector(L, 4), get_radius(L, 5))));
    return 1;
}

// sim:has_ground(self)
int check_ground(lua_State* L) {
    const Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    push_truth(L, turn.get_solids() != nullptr);
    return 1;
}

// sim:find_path_hit(self, from, offset, radius, body_radius, ignored)
int find_path_hit(lua_State* L) {
    const Turn& turn = get_turn(L);
    check_self(L, turn, 2);
    const Solids* solids = turn.get_solids();
    if (solids == nullptr) {
        luaL_error(L, "this object has no ground around it; ask with sim:has_ground");
    }
    const ObjectId ignored = lua_isnoneornil(L, 7) ? ObjectId() : get_object(L, 7);
    const std::optional<PathHit> hit = solids->find_path_hit(
        get_position(L, 3), get_vector(L, 4), get_radius(L, 5), get_radius(L, 6), ignored);
    push_value(L, hit ? Value(static_cast<double>(hit->distance)) : Value());
    push_value(L, hit && hit->object ? Value(hit->object) : Value());
    return 2;
}

// sim:find_hits(self, from, to, radius)
int find_hits(lua_State* L) {
    const Body& body = get_body(L);
    const Capsule shape{
        .from = get_vector(L, 3),
        .to = get_vector(L, 4),
        .radius = get_radius(L, 5),
    };
    push_objects(L, body.find_hits(shape));
    return 1;
}

// sim:get_use_reach(object)
int get_use_reach(lua_State* L) {
    if (const std::optional<float> reach = get_turn(L).get_use_reach(get_object(L, 2))) {
        lua_pushnumber(L, static_cast<double>(*reach));
    } else {
        lua_pushnil(L);
    }
    return 1;
}

// sim:use(object, with)
int use_object(lua_State* L) {
    get_turn(L).use(get_object(L, 2), lua_isnoneornil(L, 3) ? ObjectId() : get_object(L, 3));
    return 0;
}

// sim:send(to, what, with)
int send_message(lua_State* L) {
    Turn& turn = get_turn(L);
    const ObjectId to = get_object(L, 2);
    std::string name = luaL_checkstring(L, 3);
    turn.send_message(to, std::move(name), get_values(L, 4));
    return 0;
}

// The object would be lost.
void check_holder(lua_State* L, const Turn& turn, ObjectId id, const Destination& destination) {
    const auto* holder = std::get_if<ObjectId>(&destination);
    if (holder != nullptr && !turn.can_put_inside(id, *holder)) {
        luaL_error(L, "this turn has destroyed the holder, or put it inside the object");
    }
}

// sim:make(kind, where, values, orientation, velocity)
int make_object(lua_State* L) {
    Turn& turn = get_turn(L);
    const char* kind = luaL_checkstring(L, 2);
    if (!turn.has_kind(kind)) {
        luaL_error(L, "there is no kind %s", kind);
    }
    const Destination destination = get_destination(L, 3);
    check_holder(L, turn, {}, destination);
    const ObjectId id =
        turn.make(kind, destination, get_values(L, 4),
                  lua_isnoneornil(L, 5) ? world::Orientation() : get_orientation(L, 5),
                  lua_isnoneornil(L, 6) ? world::Vec3() : get_vector(L, 6));
    if (!id) {
        lua_pushnil(L);
    } else {
        push_object(L, id);
    }
    return 1;
}

// sim:give(object, where)
int give_object(lua_State* L) {
    Turn& turn = get_turn(L);
    const ObjectId id = get_object(L, 2);
    const Destination destination = get_destination(L, 3);
    check_holder(L, turn, id, destination);
    turn.give(id, destination);
    return 0;
}

// sim:destroy(object)
int destroy_object(lua_State* L) {
    get_turn(L).destroy(get_object(L, 2));
    return 0;
}

constexpr std::array<ScriptFunction, 40> kFunctions = {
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
        .name = "get_requests",
        .function = get_requests,
        .type = "(self: Sim, me: Handle) -> { Message }",
        .about = "Returns what the character's player asked for since its last turn. Each has\n"
                 "exactly the values that the kind's `requests` declares.",
    },
    ScriptFunction{
        .name = "get_control",
        .function = get_control_value,
        .type = "(self: Sim, me: Handle, name: string) -> vector",
        .about = "Returns the value of one of the controls of a character's player, each part\n"
                 "from -1 to 1. A held button is (1, 0, 0), and a control at rest is zero.",
    },
    ScriptFunction{
        .name = "is_held",
        .function = check_control_held,
        .type = "(self: Sim, me: Handle, name: string) -> boolean",
        .about = "Returns true while a control of a character's player is not at rest.",
    },
    ScriptFunction{
        .name = "is_pressed",
        .function = check_control_pressed,
        .type = "(self: Sim, me: Handle, name: string) -> boolean",
        .about = "Returns true in the first tick that a control is not at rest.",
    },
    ScriptFunction{
        .name = "has_body",
        .function = check_body,
        .type = "(self: Sim, me: Handle) -> boolean",
        .about = "Returns true if this object has a body that can move by now. The functions\n"
                 "below that take `me` need one, except `has_ground`, `find_path_hit` and\n"
                 "`set_orientation`.",
    },
    ScriptFunction{
        .name = "set_velocity",
        .function = set_body_velocity,
        .type = "(self: Sim, me: Handle, velocity: vector) -> ()",
        .about = "Sets how fast the body goes, in metres a second. Forces and what it hits can\n"
                 "still change that, unless its motion is \"driven\".",
    },
    ScriptFunction{
        .name = "set_angular_velocity",
        .function = set_body_angular_velocity,
        .type = "(self: Sim, me: Handle, velocity: vector) -> ()",
        .about = "Sets how fast the body turns around each direction of the world, in radians a\n"
                 "second.",
    },
    ScriptFunction{
        .name = "push",
        .function = push_body,
        .type = "(self: Sim, object: Handle, impulse: vector, at: Position?) -> ()",
        .about = "Pushes the body of this object or of another one near it, once. The impulse is\n"
                 "in kg m/s: a force in newtons times `sim.turn_seconds`. With a position, the\n"
                 "push can turn the body. It does nothing to one that is not dynamic.",
    },
    ScriptFunction{
        .name = "get_contacts",
        .function = get_contacts,
        .type = "(self: Sim, me: Handle) -> { Contact }",
        .about = "Returns what the body touched since the last turn: the ground first, and then\n"
                 "objects by id.",
    },
    ScriptFunction{
        .name = "cast",
        .function = cast_ball,
        .type = "(self: Sim, me: Handle, from: Position, offset: vector, radius: number?, "
                "lightest: number?) -> Hit?",
        .about =
            "Finds the first solid thing that a ball hits along an offset, or a ray without a\n"
            "radius. It passes through this object, and through dynamic bodies lighter than\n"
            "`lightest` kilograms. Everything is where it was when the tick began.",
    },
    ScriptFunction{
        .name = "has_fallen",
        .function = check_body_fallen,
        .type = "(self: Sim, me: Handle) -> boolean",
        .about = "Returns true once the body is below all the ground there is.",
    },
    ScriptFunction{
        .name = "set_position",
        .function = set_body_position,
        .type = "(self: Sim, me: Handle, position: Position) -> ()",
        .about = "Puts the object with its body at a position, through anything in the way. Use "
                 "`travel` for\n"
                 "a position that is not close by.",
    },
    ScriptFunction{
        .name = "travel",
        .function = travel,
        .type = "(self: Sim, me: Handle, position: Position) -> ()",
        .about =
            "Sends the body to a position anywhere in the world, at rest, when the tick ends.\n"
            "Adds 1 to `me.travels`, as going through a portal does.",
    },
    ScriptFunction{
        .name = "find_ground",
        .function = find_ground,
        .type = "(self: Sim, me: Handle, from: Position, reach: number) -> Position?",
        .about = "Finds the ground straight below a position, within `reach` metres.",
    },
    ScriptFunction{
        .name = "measure_clear",
        .function = measure_clear,
        .type = "(self: Sim, me: Handle, from: Position, offset: vector, radius: number) -> number",
        .about = "Returns how many metres a ball can move along an offset before it hits the\n"
                 "ground or a wall.",
    },
    ScriptFunction{
        .name = "has_ground",
        .function = check_ground,
        .type = "(self: Sim, me: Handle) -> boolean",
        .about = "Returns true if `find_path_hit` works now. An object without a body gets the\n"
                 "ground around it while `me.needs_ground` is true, from the tick after it is\n"
                 "set or the object wakes up.",
    },
    ScriptFunction{
        .name = "find_path_hit",
        .function = find_path_hit,
        .type = "(self: Sim, me: Handle, from: Position, offset: vector, radius: number, "
                "body_radius: number, ignored: Handle?) -> (number?, Object?)",
        .about =
            "Finds the first thing that a ball hits along an offset: ground, a wall, a portal or\n"
            "a body. Returns the distance to it, or nil if nothing is in the way, and the object\n"
            "if it is a body. For those that can move, the ball has the size `body_radius`. All "
            "are\n"
            "where they were when the tick began. The way must stay within 16 m of this object.",
    },
    ScriptFunction{
        .name = "find_hits",
        .function = find_hits,
        .type = "(self: Sim, me: Handle, from: vector, to: vector, radius: number) -> { Object }",
        .about =
            "Returns the objects whose bodies a hit shape touches, lowest id first. The shape is\n"
            "a capsule around the line between two offsets from the feet, in the world's\n"
            "directions. The others are where they were when the tick began, and this body is\n"
            "where it is now.",
    },
    ScriptFunction{
        .name = "get_position",
        .function = get_object_position,
        .type = "(self: Sim, object: Handle) -> Position?",
        .about = "Returns the position of an object. It is at the feet of whatever stands.",
    },
    ScriptFunction{
        .name = "get_orientation",
        .function = get_object_orientation,
        .type = "(self: Sim, object: Handle) -> Orientation",
        .about = "Returns how an object is turned. `object.forward` is the way it points.",
    },
    ScriptFunction{
        .name = "set_orientation",
        .function = set_object_orientation,
        .type = "(self: Sim, me: Handle, orientation: Orientation) -> ()",
        .about = "Turns this object, with its body and its look. It needs no body. Others see it\n"
                 "from the next tick, and the body turns when this one ends.",
    },
    ScriptFunction{
        .name = "make_orientation",
        .function = make_orientation,
        .type = "(self: Sim, yaw: number?, pitch: number?, roll: number?) -> Orientation",
        .about = "Returns an orientation from angles in radians. Without any, forward is east.\n"
                 "Yaw turns to the left, then pitch raises the front, and roll lowers the right\n"
                 "side.",
    },
    ScriptFunction{
        .name = "make_orientation_along",
        .function = make_orientation_along,
        .type = "(self: Sim, way: vector) -> Orientation",
        .about = "Returns the orientation that points forward along a direction, without a roll.",
    },
    ScriptFunction{
        .name = "rotate_orientation",
        .function = rotate_orientation,
        .type = "(self: Sim, orientation: Orientation, by: Orientation) -> Orientation",
        .about = "Returns an orientation turned further by another, along the world's directions.",
    },
    ScriptFunction{
        .name = "rotate",
        .function = rotate_vector,
        .type = "(self: Sim, orientation: Orientation, vector: vector) -> vector",
        .about = "Converts a vector from the directions of an object with this orientation\n"
                 "(forward, up and right) to the world's (east, up and south).",
    },
    ScriptFunction{
        .name = "rotate_back",
        .function = rotate_vector_back,
        .type = "(self: Sim, orientation: Orientation, vector: vector) -> vector",
        .about = "Converts a vector from the world's directions to those of an object with this\n"
                 "orientation.",
    },
    ScriptFunction{
        .name = "add_offset",
        .function = add_position_offset,
        .type = "(self: Sim, position: Position, offset: vector) -> Position",
        .about = "Returns the position at an offset in metres from another.",
    },
    ScriptFunction{
        .name = "get_world_time",
        .function = get_world_time,
        .type = "(self: Sim) -> number",
        .about = "Returns the world's time in seconds, which goes on while this object sleeps and\n"
                 "while the world is closed.",
    },
    ScriptFunction{
        .name = "get_seconds_since",
        .function = get_seconds_since,
        .type = "(self: Sim, moment: number) -> number",
        .about =
            "Returns the seconds since a world time, or less than zero if it is still to come.\n"
            "Use this to measure short times, because 0.3 seconds are exactly 0.3 here, and\n"
            "subtracting world times leaves an error that can cost a turn.",
    },
    ScriptFunction{
        .name = "get_position_offset",
        .function = get_position_offset,
        .type = "(self: Sim, from: Position, to: Position) -> vector",
        .about = "Returns the offset in metres from one position to another.",
    },
    ScriptFunction{
        .name = "get_use_reach",
        .function = get_use_reach,
        .type = "(self: Sim, object: Handle) -> number?",
        .about =
            "Returns how far away the object can be used from, in metres, or nil if it cannot\n"
            "be used now. Its kind says so (`get_use_reach`).",
    },
    ScriptFunction{
        .name = "use",
        .function = use_object,
        .type = "(self: Sim, object: Handle, with: Handle?) -> ()",
        .about = "Runs the object's `use` function as a turn of its own, with the object whose\n"
                 "turn it is as the user.",
    },
    ScriptFunction{
        .name = "send",
        .function = send_message,
        .type = "(self: Sim, to: Handle, what: string, with: Values?) -> ()",
        .about = "Sends a message to another object, for its next turn. It may never be read.\n"
                 "This is how to change something about another object.",
    },
    ScriptFunction{
        .name = "make",
        .function = make_object,
        .type = "(self: Sim, kind: string, where: Where, carrying: Values?, "
                "orientation: Orientation?, velocity: vector?) -> Object?",
        .about = "Creates an object, which exists from the next tick. Returns nil if the kind\n"
                 "does not exist.",
    },
    ScriptFunction{
        .name = "give",
        .function = give_object,
        .type = "(self: Sim, object: Handle, where: Where) -> ()",
        .about = "Gives an object to another holder, or puts it down at a position.",
    },
    ScriptFunction{
        .name = "destroy",
        .function = destroy_object,
        .type = "(self: Sim, object: Handle) -> ()",
        .about = "Destroys an object and everything it holds.",
    },
};

} // namespace

std::span<const ScriptFunction> get_script_functions() {
    return kFunctions;
}

void add_object_fields(lua_State* L) {
    add_object_fields(L, read_object_field);
    lua_pushlightuserdata(L, nullptr);
    lua_getmetatable(L, -1);
    lua_setreadonly(L, -1, 0);
    lua_pushcfunction(L, write_object_field, "newindex");
    lua_setfield(L, -2, "__newindex");
    lua_setreadonly(L, -1, 1);
    lua_pop(L, 2);
}

void add_object_fields(lua_State* L, lua_CFunction read) {
    // All light userdata share one metatable.
    lua_pushlightuserdata(L, nullptr);
    lua_createtable(L, 0, 3);
    lua_pushcfunction(L, read, "index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, format_object, "tostring");
    lua_setfield(L, -2, "__tostring");
    lua_setreadonly(L, -1, 1);
    lua_setmetatable(L, -2);
    lua_pop(L, 1);
}

} // namespace sim
