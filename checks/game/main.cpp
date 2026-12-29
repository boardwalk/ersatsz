// Checks the game's scripts (assets/kinds and assets/dungeon), with checks that are
// scripts too. It runs every checks/game/NAME.luau, which returns a function that gets a
// `Check` (types/check.luau), and those in checks/dungeon, which use the modules of the
// dungeons' scripts directly. Nothing here may name anything of the game. Run it from
// the repository's root. Usage: ersatsz-gamecheck [NAME], for only one script

#include "bot/walker.h"
#include "common/check.h"
#include "common/scripts.h"
#include "dungeon/generator.h"
#include "game/object_messages.h"
#include "logging/logging.h"
#include "physics/runtime.h"
#include "script/machine.h"
#include "sim/input.h"
#include "sim/object.h"
#include "sim/sim.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

const logging::Tag kLog("game check");
constexpr world::Cell kMiddle{100, 40, 100};

world::Vec3 get_vector(lua_State* L, int index) {
    const float* parts = luaL_checkvector(L, index);
    return {parts[0], parts[1], parts[2]}; // NOLINT(*-pointer-arithmetic)
}

// A size or position in whole cells.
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

world::Position get_position(world::Vec3 offset) {
    return world::normalize(world::add_offset(world::make_position(kMiddle), offset));
}

world::Vec3 get_offset(const world::Position& position) {
    return world::get_offset(world::make_position(kMiddle), position);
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
        if (lua_getfield(L, table, "position"); !lua_isnil(L, -1)) {
            const world::Position position = get_position(get_vector(L, -1));
            lua_pop(L, 1);
            return position;
        }
        lua_getfield(L, table, "object");
        const sim::ObjectId id{static_cast<std::uint64_t>(luaL_checknumber(L, -1))};
        lua_pop(L, 2);
        return id;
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
    } else if (const auto* object = std::get_if<sim::ObjectId>(&value)) {
        lua_pushnumber(L, static_cast<double>(object->value));
    } else if (const auto* position = std::get_if<world::Position>(&value)) {
        push_vector(L, get_offset(*position));
    } else {
        lua_pushnil(L);
    }
}

struct World {
    explicit World(const std::vector<world::Piece>& ground)
        : simulation(ground, {}, {}, check::load_kinds()) {}

    void send(const game::PartitionMessage& message) {
        simulation.send_to_partition(message.at, message.name, message.values);
    }

    sim::Simulation simulation;
    sim::Inputs inputs;
    sim::CharacterId last_character;
};

// The world that a method was called on. The calling script holds it in a table.
World& get_world(lua_State* L) {
    return *static_cast<World*>(lua_tolightuserdata(L, lua_upvalueindex(1)));
}

sim::CharacterId get_character(lua_State* L, int index) {
    const sim::CharacterId id{static_cast<std::uint64_t>(luaL_checknumber(L, index))};
    if (!get_world(L).simulation.has_character(id)) {
        luaL_error(L, "there is no character %d", static_cast<int>(id.value));
    }
    return id;
}

int add_character(lua_State* L) {
    World& world = get_world(L);
    world.last_character = world.last_character + 1;
    world.simulation.add_character(world.last_character, get_position(get_vector(L, 2)));
    lua_pushnumber(L, static_cast<double>(world.last_character.value));
    return 1;
}

int move_character(lua_State* L) {
    World& world = get_world(L);
    const world::Position position = get_position(get_vector(L, 3));
    sim::CharacterObjects moved = world.simulation.remove_character(get_character(L, 2));
    moved.character.position = position;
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

int set_control(lua_State* L) {
    sim::set_control(get_world(L).inputs[get_character(L, 2)], luaL_checkstring(L, 3),
                     get_vector(L, 4));
    return 0;
}

// None if there is no table there.
sim::Values get_values(lua_State* L, int index) {
    sim::Values values;
    if (lua_isnoneornil(L, index)) {
        return values;
    }
    luaL_checktype(L, index, LUA_TTABLE);
    for (lua_pushnil(L); lua_next(L, index) != 0; lua_pop(L, 1)) {
        // Only strings, because lua_tostring would change a number in place.
        luaL_checktype(L, -2, LUA_TSTRING);
        sim::set_value(values, lua_tostring(L, -2), get_value(L, -1));
    }
    return values;
}

int ask(lua_State* L) {
    const sim::CharacterId who = get_character(L, 2);
    const bool is_accepted =
        get_world(L).simulation.send_request(who, luaL_checkstring(L, 3), get_values(L, 4));
    lua_pushboolean(L, is_accepted ? 1 : 0);
    return 1;
}

int walk(lua_State* L) {
    World& world = get_world(L);
    const sim::CharacterId who = get_character(L, 2);
    luaL_checktype(L, 3, LUA_TTABLE);
    std::vector<world::Position> positions;
    for (int index = 1; index <= lua_objlen(L, 3); ++index) {
        lua_rawgeti(L, 3, index);
        positions.push_back(get_position(get_vector(L, -1)));
        lua_pop(L, 1);
    }
    const std::uint64_t ticks =
        world.simulation.get_tick_rate().convert_to_ticks(luaL_checknumber(L, 4));
    bot::Walker walker(positions);
    for (std::uint64_t tick = 0; tick < ticks && walker.count_places_reached() < positions.size();
         ++tick) {
        world.inputs[who] = walker.choose_input(world.simulation, who);
        world.simulation.step(world.inputs);
    }
    world.inputs[who] = {};
    lua_pushboolean(L, walker.count_places_reached() >= positions.size() ? 1 : 0);
    return 1;
}

int add_object(lua_State* L) {
    sim::Values values = get_values(L, 4);
    get_world(L).send(game::make_object_message(luaL_checkstring(L, 2),
                                                get_position(get_vector(L, 3)), std::move(values)));
    return 0;
}

int make_dungeon_again(lua_State* L) {
    get_world(L).send({
        .at = get_position({}),
        .name = "place_made",
        .values = {{"dungeon", luaL_checknumber(L, 2)}, {"making", luaL_checknumber(L, 3)}},
    });
    return 0;
}

void push_object(lua_State* L, const sim::Simulation& simulation, const sim::ObjectInfo& object) {
    lua_newtable(L);
    lua_pushnumber(L, static_cast<double>(object.id.value));
    lua_setfield(L, -2, "id");
    lua_pushlstring(L, object.kind.data(), object.kind.size());
    lua_setfield(L, -2, "kind");
    if (object.owner) {
        lua_pushnumber(L, static_cast<double>(object.owner.value));
        lua_setfield(L, -2, "owner");
    }
    push_vector(L, get_offset(object.position));
    lua_setfield(L, -2, "position");
    lua_newtable(L);
    if (const sim::Values* values = simulation.get_objects().get_values(object.id)) {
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
    std::vector<sim::ObjectInfo> objects = simulation.get_objects().collect_infos();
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
        world.simulation.step(world.inputs);
    }
    return 0;
}

int skip_seconds(lua_State* L) {
    sim::Simulation& simulation = get_world(L).simulation;
    sim::WorldClock clock = simulation.get_clock();
    clock.time += luaL_checknumber(L, 2);
    simulation.set_clock(clock);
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
    Method{.name = "set_control", .function = set_control},
    Method{.name = "ask", .function = ask},
    Method{.name = "walk", .function = walk},
    Method{.name = "add_object", .function = add_object},
    Method{.name = "make_dungeon_again", .function = make_dungeon_again},
    Method{.name = "find_objects", .function = find_objects},
    Method{.name = "step", .function = step},
    Method{.name = "skip_seconds", .function = skip_seconds},
};

// Everything that the scripts of one check made.
struct Made {
    std::vector<std::unique_ptr<World>> worlds;
    std::vector<std::unique_ptr<world::Level>> levels;
};

Made& get_made(lua_State* L) {
    return *static_cast<Made*>(lua_tolightuserdata(L, lua_upvalueindex(1)));
}

World& push_world(lua_State* L, const std::vector<world::Piece>& ground) {
    World& world = *get_made(L).worlds.emplace_back(std::make_unique<World>(ground));
    lua_newtable(L);
    for (const Method& method : kWorldMethods) {
        lua_pushlightuserdata(L, &world);
        lua_pushcclosure(L, method.function, method.name, 1);
        lua_setfield(L, -2, method.name);
    }
    return world;
}

int make_world(lua_State* L) {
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
    push_world(L, ground);
    return 1;
}

int make_dungeon_world(lua_State* L) {
    const auto& level =
        *static_cast<const world::Level*>(lua_tolightuserdata(L, lua_upvalueindex(2)));
    World& world = push_world(L, level.pieces);
    for (const game::PartitionMessage& message : game::make_object_messages(level, true)) {
        world.send(message);
    }
    return 1;
}

// Sets a field of the table on top of the stack to a list. `push_each` pushes one.
template <typename List, typename Push>
void set_list(lua_State* L, const char* name, const List& list, Push push_each) {
    lua_newtable(L);
    int count = 0;
    for (const auto& each : list) {
        push_each(each);
        count += 1;
        lua_rawseti(L, -2, count);
    }
    lua_setfield(L, -2, name);
}

void push_box(lua_State* L, const world::Position& low, world::Vec3 size) {
    lua_newtable(L);
    push_vector(L, get_offset(low));
    lua_setfield(L, -2, "low");
    push_vector(L, size);
    lua_setfield(L, -2, "size");
}

void push_way(lua_State* L, const std::array<world::Position, 2>& way) {
    lua_newtable(L);
    push_vector(L, get_offset(way.front()));
    lua_setfield(L, -2, "from");
    push_vector(L, get_offset(way.back()));
    lua_setfield(L, -2, "to");
}

void push_level_object(lua_State* L, const world::LevelObject& object) {
    lua_newtable(L);
    lua_pushlstring(L, object.kind.data(), object.kind.size());
    lua_setfield(L, -2, "kind");
    push_vector(L, get_offset(object.position));
    lua_setfield(L, -2, "position");
    lua_newtable(L);
    for (const auto& [name, value] : object.values) {
        std::visit([&](const auto& each) { push_value(L, sim::Value(each)); }, value);
        lua_setfield(L, -2, name.c_str());
    }
    lua_setfield(L, -2, "values");
}

void push_dungeon(lua_State* L, dungeon::GeneratedDungeon made) {
    Made& all = get_made(L);
    world::Level& level =
        *all.levels.emplace_back(std::make_unique<world::Level>(std::move(made.level)));
    lua_newtable(L);
    push_vector(L, get_offset(world::make_position(made.outside.inside.low)));
    lua_setfield(L, -2, "low");
    push_vector(L, world::convert_to_metres(made.outside.inside.size));
    lua_setfield(L, -2, "size");
    push_vector(L, get_offset(level.start));
    lua_setfield(L, -2, "start");
    set_list(L, "circuit", level.circuit,
             [&](const world::Position& position) { push_vector(L, get_offset(position)); });
    set_list(L, "drops", made.drops, [&](const auto& way) { push_way(L, way); });
    set_list(L, "doors", made.doors, [&](const auto& way) { push_way(L, way); });
    set_list(L, "pieces", level.pieces, [&](const world::Piece& piece) {
        const world::Bounds bounds = world::get_bounds(piece);
        push_box(L, bounds.low, bounds.size);
    });
    // The last ones are outside.
    set_list(
        L, "spaces",
        std::span(std::as_const(level.spaces)).first(level.spaces.size() - level.open_space_count),
        [&](const world::Space& space) {
            lua_newtable(L);
            int count = 0;
            for (const world::Box& box : space.boxes) {
                push_box(L, world::make_position(box.low), world::convert_to_metres(box.size));
                count += 1;
                lua_rawseti(L, -2, count);
            }
        });
    set_list(L, "objects", level.objects,
             [&](const world::LevelObject& object) { push_level_object(L, object); });
    lua_pushlightuserdata(L, &all);
    lua_pushlightuserdata(L, &level);
    lua_pushcclosure(L, make_dungeon_world, "make_world", 2);
    lua_setfield(L, -2, "make_world");
}

int make_dungeon(lua_State* L) {
    const std::string plan = luaL_checkstring(L, 1);
    const auto seed = static_cast<std::uint64_t>(luaL_checknumber(L, 2));
    const dungeon::Kind* kind = check::get_dungeons()->find_kind_with(plan);
    if (kind == nullptr) {
        luaL_error(L, "no kind brings ground with the plan %s", plan.c_str());
    }
    push_dungeon(L, check::get_dungeons()->make_alone(kind->name, plan, seed, kMiddle));
    return 1;
}

int make_room_samples(lua_State* L) {
    lua_newtable(L);
    int count = 0;
    for (dungeon::RoomSample& sample : check::get_dungeons()->make_room_samples(kMiddle)) {
        dungeon::GeneratedDungeon made;
        made.level = std::move(sample.level);
        push_dungeon(L, std::move(made));
        count += 1;
        lua_rawseti(L, -2, count);
    }
    return 1;
}

int expect(lua_State* L) {
    luaL_where(L, 1);
    const std::string where = lua_tostring(L, -1);
    check::expect(lua_toboolean(L, 1) != 0, where + luaL_checkstring(L, 2));
    return 0;
}

// Pushes the table that a check gets.
void push_check(lua_State* L, Made& made) {
    lua_newtable(L);
    for (const Method& method : {
             Method{.name = "make_world", .function = make_world},
             Method{.name = "make_dungeon", .function = make_dungeon},
             Method{.name = "make_room_samples", .function = make_room_samples},
             Method{.name = "expect", .function = expect},
         }) {
        lua_pushlightuserdata(L, &made);
        lua_pushcclosure(L, method.function, method.name, 1);
        lua_setfield(L, -2, method.name);
    }
    set_list(L, "control_names", sim::make_sample_input().controls,
             [&](const sim::Control& control) { lua_pushstring(L, control.name.c_str()); });
}

// Runs the scripts in one of the folders of checks, or only the one named `only`.
// Returns their number.
std::size_t run_scripts(const std::filesystem::path& checks, const char* types,
                        std::string_view only) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(checks)) {
        if (entry.path().extension() == ".luau" && (only.empty() || entry.path().stem() == only)) {
            files.push_back(entry.path().lexically_relative(checks.parent_path()));
        }
    }
    std::ranges::sort(files);
    Made made;
    script::Scripts scripts = *check::get_scripts();
    script::add_scripts(scripts, checks);
    script::Machine machine(kLog,
                            std::make_shared<const script::CompiledScripts>(
                                std::make_shared<const script::Scripts>(std::move(scripts))),
                            std::vector<std::string>{types});
    // A check runs worlds of its own, which is slow with a sanitizer.
    machine.set_limit(120.0);
    lua_State* L = machine.get_state();
    for (std::filesystem::path& file : files) {
        machine.run(file.replace_extension().generic_string());
        push_check(L, made);
        machine.call(1, 0);
        made = {};
    }
    return files.size();
}

int run(std::string_view only) {
    const physics::Runtime runtime;
    const std::size_t count = run_scripts("checks/game", "@check", only) +
                              run_scripts("checks/dungeon", "@dungeon", only);
    check::expect(count > 0, "there are checks to run");
    return check::print_summary(std::format("ersatsz-gamecheck {}", only));
}

} // namespace

int main(int argc, char** argv) {
    return check::run_checks([&] { return run(argc > 1 ? argv[1] : ""); });
}
