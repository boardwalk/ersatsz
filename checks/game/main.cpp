// Checks the game's scripts (assets/kinds), with checks that are scripts too. It runs
// every checks/game/NAME.luau, which returns a function that gets a `Check`
// (types/check.luau). Nothing here may name anything of the game. Run it from the
// repository's root.

#include "common/check.h"
#include "game/object_messages.h"
#include "logging/logging.h"
#include "physics/runtime.h"
#include "script/machine.h"
#include "sim/input.h"
#include "sim/object.h"
#include "sim/sim.h"
#include "world/pieces.h"
#include "world/position.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

const logging::Tag kLog("game check");
constexpr const char* kFolder = "checks/game";
constexpr world::Cell kMiddle{100, 40, 100};

world::Vec3 get_vector(lua_State* L, int index) {
    const float* parts = luaL_checkvector(L, index);
    return {parts[0], parts[1], parts[2]}; // NOLINT(*-pointer-arithmetic)
}

// A size or place in whole cells.
world::Cell get_cell_field(lua_State* L, int index, const char* name) {
    const auto convert = [](float metres) {
        return static_cast<std::int32_t>(std::lround(metres / world::kCellSize));
    };
    lua_getfield(L, index, name);
    const world::Vec3 metres = get_vector(L, -1);
    lua_pop(L, 1);
    return {convert(metres.x), convert(metres.y), convert(metres.z)};
}

void push_vector(lua_State* L, world::Vec3 vector) {
    lua_pushvector(L, vector.x, vector.y, vector.z);
}

world::Position get_place(world::Vec3 offset) {
    return world::normalize(world::add_offset(world::make_position(kMiddle), offset));
}

world::Vec3 get_offset(const world::Position& place) {
    return world::get_offset(world::make_position(kMiddle), place);
}

sim::Value get_value(lua_State* L, int index) {
    switch (lua_type(L, index)) {
    case LUA_TBOOLEAN:
        return lua_toboolean(L, index) != 0;
    case LUA_TNUMBER:
        return lua_tonumber(L, index);
    case LUA_TSTRING:
        return std::string(lua_tostring(L, index));
    case LUA_TVECTOR:
        return get_vector(L, index);
    case LUA_TTABLE: {
        const int table = lua_absindex(L, index);
        if (lua_getfield(L, table, "place"); !lua_isnil(L, -1)) {
            const world::Position place = get_place(get_vector(L, -1));
            lua_pop(L, 1);
            return place;
        }
        lua_getfield(L, table, "object");
        const auto id = static_cast<sim::ObjectId>(luaL_checknumber(L, -1));
        lua_pop(L, 2);
        return sim::ObjectRef{.id = id};
    }
    default:
        luaL_error(L, "a value cannot be a %s", luaL_typename(L, index));
    }
}

void push_value(lua_State* L, const sim::Value& value) {
    if (const auto* boolean = std::get_if<bool>(&value)) {
        lua_pushboolean(L, *boolean ? 1 : 0);
    } else if (const auto* number = std::get_if<double>(&value)) {
        lua_pushnumber(L, *number);
    } else if (const auto* text = std::get_if<std::string>(&value)) {
        lua_pushlstring(L, text->data(), text->size());
    } else if (const auto* vector = std::get_if<world::Vec3>(&value)) {
        push_vector(L, *vector);
    } else if (const auto* object = std::get_if<sim::ObjectRef>(&value)) {
        lua_pushnumber(L, static_cast<double>(object->id));
    } else if (const auto* place = std::get_if<world::Position>(&value)) {
        push_vector(L, get_offset(*place));
    } else {
        lua_pushnil(L);
    }
}

struct World {
    explicit World(const std::vector<world::Piece>& ground)
        : simulation(ground, {}, {}, game::load_kinds()) {}

    void send(const game::PartitionMessage& message) {
        simulation.send_to_partition(message.at, message.name, message.values);
    }

    sim::Simulation simulation;
    sim::Inputs inputs;
    sim::CharacterId last_character = 0;
};

// The world that a method was called on. The calling script holds it in a table.
World& get_world(lua_State* L) {
    return *static_cast<World*>(lua_tolightuserdata(L, lua_upvalueindex(1)));
}

sim::CharacterId get_character(lua_State* L, int index) {
    const auto id = static_cast<sim::CharacterId>(luaL_checknumber(L, index));
    if (!get_world(L).simulation.has_character(id)) {
        luaL_error(L, "there is no character %d", static_cast<int>(id));
    }
    return id;
}

int add_character(lua_State* L) {
    World& world = get_world(L);
    world.last_character += 1;
    world.simulation.add_character(world.last_character, get_place(get_vector(L, 2)));
    lua_pushnumber(L, static_cast<double>(world.last_character));
    return 1;
}

int move_character(lua_State* L) {
    World& world = get_world(L);
    const world::Position place = get_place(get_vector(L, 3));
    sim::CharacterObjects moved = world.simulation.remove_character(get_character(L, 2));
    moved.character.position = place;
    world.simulation.add_character(std::move(moved));
    return 0;
}

int set_held_buttons(lua_State* L) {
    sim::Input& input = get_world(L).inputs[get_character(L, 2)];
    const world::Vec3 stick = sim::get_control(input, sim::kMoveControl);
    input = {};
    sim::set_control(input, sim::kMoveControl, stick);
    luaL_checktype(L, 3, LUA_TTABLE);
    for (int index = 1; index <= lua_objlen(L, 3); ++index) {
        lua_rawgeti(L, 3, index);
        sim::push_control(input, luaL_checkstring(L, -1));
        lua_pop(L, 1);
    }
    return 0;
}

int push(lua_State* L) {
    const world::Vec3 way = get_vector(L, 3);
    sim::set_control(get_world(L).inputs[get_character(L, 2)], sim::kMoveControl,
                     {way.x, -way.z, 0.0F});
    return 0;
}

int add_object(lua_State* L) {
    sim::Values values;
    if (!lua_isnoneornil(L, 4)) {
        luaL_checktype(L, 4, LUA_TTABLE);
        for (lua_pushnil(L); lua_next(L, 4) != 0; lua_pop(L, 1)) {
            // Only strings, because lua_tostring would change a number in place.
            luaL_checktype(L, -2, LUA_TSTRING);
            sim::set_value(values, lua_tostring(L, -2), get_value(L, -1));
        }
    }
    get_world(L).send(game::make_object_message(luaL_checkstring(L, 2), get_place(get_vector(L, 3)),
                                                std::move(values)));
    return 0;
}

int remove_site(lua_State* L) {
    get_world(L).send({
        .at = get_place({}),
        .name = "remove_site_objects",
        .values = {{"site", luaL_checknumber(L, 2)}},
    });
    return 0;
}

void push_object(lua_State* L, const sim::Simulation& simulation, const sim::ObjectInfo& object) {
    lua_newtable(L);
    lua_pushnumber(L, static_cast<double>(object.id));
    lua_setfield(L, -2, "id");
    lua_pushlstring(L, object.kind.data(), object.kind.size());
    lua_setfield(L, -2, "kind");
    if (object.owner != 0) {
        lua_pushnumber(L, static_cast<double>(object.owner));
        lua_setfield(L, -2, "owner");
    }
    push_vector(L, get_offset(object.position));
    lua_setfield(L, -2, "place");
    lua_newtable(L);
    if (const sim::Values* values = simulation.get_values(object.id)) {
        for (const auto& [name, value] : *values) {
            push_value(L, value);
            lua_setfield(L, -2, name.c_str());
        }
    }
    lua_setfield(L, -2, "values");
}

int find_objects(lua_State* L) {
    const sim::Simulation& simulation = get_world(L).simulation;
    const std::string kind = luaL_checkstring(L, 2);
    std::vector<sim::ObjectInfo> objects = simulation.get_objects();
    std::ranges::sort(objects, {}, &sim::ObjectInfo::id);
    lua_newtable(L);
    int count = 0;
    for (const sim::ObjectInfo& object : objects) {
        if (object.kind == kind) {
            push_object(L, simulation, object);
            count += 1;
            lua_rawseti(L, -2, count);
        }
    }
    return 1;
}

int step(lua_State* L) {
    World& world = get_world(L);
    const int ticks = luaL_checkinteger(L, 2);
    for (int tick = 0; tick < ticks; ++tick) {
        world.simulation.step(world.inputs, {.characters_collide = true});
    }
    return 0;
}

int skip_seconds(lua_State* L) {
    sim::Simulation& simulation = get_world(L).simulation;
    const auto ticks =
        static_cast<std::uint64_t>(std::llround(luaL_checknumber(L, 2) * sim::kTicksPerSecond));
    simulation.set_tick(simulation.get_tick() + ticks);
    return 0;
}

struct Method {
    const char* name;
    lua_CFunction function;
};

constexpr std::array kWorldMethods = {
    Method{.name = "add_character", .function = add_character},
    Method{.name = "move_character", .function = move_character},
    Method{.name = "hold", .function = set_held_buttons},
    Method{.name = "push", .function = push},
    Method{.name = "add_object", .function = add_object},
    Method{.name = "remove_site", .function = remove_site},
    Method{.name = "find_objects", .function = find_objects},
    Method{.name = "step", .function = step},
    Method{.name = "skip_seconds", .function = skip_seconds},
};

using Worlds = std::vector<std::unique_ptr<World>>;

int make_world(lua_State* L) {
    auto* worlds = static_cast<Worlds*>(lua_tolightuserdata(L, lua_upvalueindex(1)));
    luaL_checktype(L, 1, LUA_TTABLE);
    std::vector<world::Piece> ground;
    for (int index = 1; index <= lua_objlen(L, 1); ++index) {
        lua_rawgeti(L, 1, index);
        const int box = lua_absindex(L, -1);
        ground.push_back(world::make_grid_piece(world::Shape::Box,
                                                {
                                                    .low = kMiddle + get_cell_field(L, box, "low"),
                                                    .size = get_cell_field(L, box, "size"),
                                                },
                                                world::Surface::Stone, world::Side::East));
        lua_pop(L, 1);
    }
    World* world = worlds->emplace_back(std::make_unique<World>(ground)).get();
    lua_newtable(L);
    for (const Method& method : kWorldMethods) {
        lua_pushlightuserdata(L, world);
        lua_pushcclosure(L, method.function, method.name, 1);
        lua_setfield(L, -2, method.name);
    }
    return 1;
}

int expect(lua_State* L) {
    luaL_where(L, 1);
    const std::string where = lua_tostring(L, -1);
    check::expect(lua_toboolean(L, 1) != 0, where + luaL_checkstring(L, 2));
    return 0;
}

int run() {
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(kFolder)) {
        if (entry.path().extension() == ".luau") {
            names.push_back(entry.path().stem().string());
        }
    }
    std::ranges::sort(names);
    check::expect(!names.empty(), "there are checks to run");
    const physics::Runtime runtime;
    Worlds worlds;
    const script::Machine machine(kLog, kFolder, "@check");
    lua_State* L = machine.get_state();
    for (const std::string& name : names) {
        machine.run(name);
        lua_newtable(L);
        lua_pushlightuserdata(L, &worlds);
        lua_pushcclosure(L, make_world, "make_world", 1);
        lua_setfield(L, -2, "make_world");
        lua_pushcfunction(L, expect, "expect");
        lua_setfield(L, -2, "expect");
        machine.call(1, 0);
        worlds.clear();
    }
    return check::print_summary("ersatsz-gamecheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
