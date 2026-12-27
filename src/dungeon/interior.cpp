#include "dungeon/interior.h"

#include "chance/chance.h"
#include "logging/logging.h"
#include "lua.h"
#include "lualib.h"
#include "script/machine.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <string_view>
#include <type_traits>
#include <utility>

namespace dungeon {

namespace {

const logging::Tag kLog("dungeon");

constexpr int kChanceTag = 1;

int choose_below(lua_State* L) {
    auto* chance = static_cast<chance::Stream*>(lua_touserdatatagged(L, 1, kChanceTag));
    const double count = luaL_checknumber(L, 2);
    const bool is_possible = count >= 1.0 && count <= 4294967295.0;
    if (chance == nullptr || !is_possible) {
        luaL_error(L, "choose_below needs a count of at least 1");
    }
    lua_pushnumber(L, chance->choose_below(static_cast<std::uint32_t>(count)));
    return 1;
}

// Each stream has its own seed. The dungeon's seed is in an upvalue, as a
// pointer that is never followed.
int make_chance(lua_State* L) {
    const auto seed = std::bit_cast<std::uint64_t>(lua_tolightuserdata(L, lua_upvalueindex(1)));
    const auto stream = static_cast<std::uint64_t>(luaL_checknumber(L, 2));
    void* made = lua_newuserdatatagged(L, sizeof(chance::Stream), kChanceTag);
    new (made) chance::Stream(chance::Stream(chance::Stream(seed).get_next() + stream).get_next());
    lua_getuserdatametatable(L, kChanceTag);
    lua_setmetatable(L, -2);
    return 1;
}

void push_cell(lua_State* L, world::Cell cell) {
    lua_pushvector(L, static_cast<float>(cell.x), static_cast<float>(cell.y),
                   static_cast<float>(cell.z));
}

// Reads what the scripts return. Each function reads the value on top of the
// stack and leaves it there.
class Reader {
public:
    explicit Reader(const script::Machine& machine) : machine_(machine), L(machine.get_state()) {}

    [[nodiscard]] Interior read_interior() const {
        return {
            .attempt = static_cast<std::uint32_t>(read_field("attempt", &Reader::read_number)),
            .spaces =
                read_field("spaces", &Reader::read_list<&Reader::read_list<&Reader::read_box>>),
            .parts = read_field("parts", &Reader::read_list<&Reader::read_part>),
            .objects = read_field("objects", &Reader::read_list<&Reader::read_object>),
            .exit = read_field("exit", &Reader::read_exit),
            .circuit = read_field("circuit", &Reader::read_list<&Reader::read_cell>),
            .room_names = read_field("room_names", &Reader::read_list<&Reader::read_text>),
            .drops = read_field("drops", &Reader::read_list<&Reader::read_pair>),
            .doors = read_field("doors", &Reader::read_list<&Reader::read_pair>),
        };
    }

    [[nodiscard]] std::vector<Kind> read_kinds() const {
        return read_field("kinds", &Reader::read_list<&Reader::read_kind>);
    }

    template <auto kReadEach>
    [[nodiscard]] std::vector<std::invoke_result_t<decltype(kReadEach), const Reader&>>
    read_list() const {
        check_type(LUA_TTABLE);
        std::vector<std::invoke_result_t<decltype(kReadEach), const Reader&>> list;
        const int count = lua_objlen(L, -1);
        list.reserve(static_cast<std::size_t>(count));
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, -1, i);
            list.push_back((this->*kReadEach)());
            lua_pop(L, 1);
        }
        return list;
    }

private:
    static constexpr std::array<std::string_view, 4> kSideNames = {
        "east",
        "south",
        "west",
        "north",
    };

    void check_type(int type) const {
        if (lua_type(L, -1) != type) {
            machine_.stop(std::format("a dungeon has a {} in place of a {}", luaL_typename(L, -1),
                                      lua_typename(L, type)));
        }
    }

    template <typename T>
    [[nodiscard]] T read_field(const char* name, T (Reader::*read)() const) const {
        check_type(LUA_TTABLE);
        lua_getfield(L, -1, name);
        T value = (this->*read)();
        lua_pop(L, 1);
        return value;
    }

    [[nodiscard]] double read_number() const {
        check_type(LUA_TNUMBER);
        return lua_tonumber(L, -1);
    }

    [[nodiscard]] std::string read_text() const {
        check_type(LUA_TSTRING);
        return lua_tostring(L, -1);
    }

    [[nodiscard]] world::Vec3 read_vector() const {
        check_type(LUA_TVECTOR);
        const float* parts = lua_tovector(L, -1);
        return {parts[0], parts[1], parts[2]};
    }

    [[nodiscard]] world::Cell read_cell() const {
        const world::Vec3 read = read_vector();
        const auto is_whole = [](float value) {
            return std::abs(value) < 65536.0F && std::floor(value) == value;
        };
        if (!is_whole(read.x) || !is_whole(read.y) || !is_whole(read.z)) {
            machine_.stop("a dungeon has a position or size that is not in whole cells");
        }
        return {static_cast<std::int32_t>(read.x), static_cast<std::int32_t>(read.y),
                static_cast<std::int32_t>(read.z)};
    }

    [[nodiscard]] Kind read_kind() const {
        return {
            .name = read_field("name", &Reader::read_text),
            .shape = read_field("shape", &Reader::read_cell),
        };
    }

    [[nodiscard]] world::Box read_box() const {
        return {
            .low = read_field("low", &Reader::read_cell),
            .size = read_field("size", &Reader::read_cell),
        };
    }

    [[nodiscard]] world::Side read_side() const {
        const std::string name = read_text();
        const auto* const found = std::ranges::find(kSideNames, name);
        if (found == kSideNames.end()) {
            machine_.stop("a dungeon has an unknown side: " + name);
        }
        return static_cast<world::Side>(found - kSideNames.begin());
    }

    [[nodiscard]] Part read_part() const {
        const std::string shape = read_field("shape", &Reader::read_text);
        if (shape == "ramp") {
            return {
                .shape = world::Shape::Ramp,
                .box = read_box(),
                .high_side = read_field("high_side", &Reader::read_side),
            };
        }
        if (shape != "box") {
            machine_.stop("a dungeon has a part of an unknown shape: " + shape);
        }
        return {.box = read_box()};
    }

    [[nodiscard]] InteriorObject read_object() const {
        return {
            .kind = read_field("kind", &Reader::read_text),
            .cell = read_field("at", &Reader::read_cell),
            .values = read_field("values", &Reader::read_values),
        };
    }

    // Sorted by name, because the order in a table means nothing.
    [[nodiscard]] ObjectValues read_values() const {
        check_type(LUA_TTABLE);
        ObjectValues values;
        for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1)) {
            const std::string name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
            switch (lua_type(L, -1)) {
            case LUA_TBOOLEAN:
                values.emplace_back(name, lua_toboolean(L, -1) != 0);
                break;
            case LUA_TNUMBER:
                values.emplace_back(name, read_number());
                break;
            case LUA_TSTRING:
                values.emplace_back(name, read_text());
                break;
            case LUA_TVECTOR:
                values.emplace_back(name, read_vector());
                break;
            default:
                machine_.stop("an object of a dungeon has an unsuitable value: " + name);
            }
        }
        std::ranges::sort(values, {}, [](const auto& value) { return value.first; });
        return values;
    }

    [[nodiscard]] std::optional<Exit> read_exit() const {
        if (lua_isnil(L, -1)) {
            return std::nullopt;
        }
        return Exit{
            .cell = read_field("at", &Reader::read_cell),
            .side = read_field("side", &Reader::read_side),
        };
    }

    [[nodiscard]] std::array<world::Cell, 2> read_pair() const {
        return {read_field("from", &Reader::read_cell), read_field("to", &Reader::read_cell)};
    }

    const script::Machine& machine_;
    lua_State* L;
};

class Generator {
public:
    explicit Generator(script::SharedScripts scripts)
        : machine_(kLog, std::move(scripts), "@dungeon") {
        lua_State* L = machine_.get_state();
        lua_createtable(L, 0, 1);
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, choose_below, "choose_below");
        lua_setfield(L, -2, "choose_below");
        lua_setfield(L, -2, "__index");
        lua_setuserdatametatable(L, kChanceTag);
        machine_.run("dungeon/main");
        if (!lua_istable(L, -1)) {
            machine_.stop("main.luau does not return a table");
        }
        main_ref_ = lua_ref(L, -1);
        lua_pop(L, 1);
    }

    [[nodiscard]] const script::SharedScripts& get_scripts() const {
        return machine_.get_scripts();
    }

    [[nodiscard]] std::optional<Interior> generate(const Request& request) const {
        lua_State* L = machine_.get_state();
        push_function("generate");
        lua_createtable(L, 0, 5);
        lua_pushlstring(L, request.kind.data(), request.kind.size());
        lua_setfield(L, -2, "kind");
        push_cell(L, request.size);
        lua_setfield(L, -2, "size");
        push_cell(L, request.entrance);
        lua_setfield(L, -2, "entrance");
        lua_pushnumber(L, request.first_attempt);
        lua_setfield(L, -2, "first_attempt");
        lua_pushlightuserdata(L, std::bit_cast<void*>(request.seed));
        lua_pushcclosure(L, make_chance, "make_chance", 1);
        lua_setfield(L, -2, "make_chance");
        machine_.call(1, 1);
        std::optional<Interior> interior;
        if (!lua_isnil(L, -1)) {
            interior = Reader(machine_).read_interior();
        }
        lua_pop(L, 1);
        return interior;
    }

    [[nodiscard]] std::vector<Kind> read_kinds() const {
        lua_State* L = machine_.get_state();
        lua_getref(L, main_ref_);
        std::vector<Kind> kinds = Reader(machine_).read_kinds();
        lua_pop(L, 1);
        return kinds;
    }

    [[nodiscard]] std::vector<Interior> make_samples() const {
        push_function("make_samples");
        machine_.call(0, 1);
        const Reader reader(machine_);
        std::vector<Interior> samples = reader.read_list<&Reader::read_interior>();
        lua_pop(machine_.get_state(), 1);
        return samples;
    }

private:
    void push_function(const char* name) const {
        lua_State* L = machine_.get_state();
        lua_getref(L, main_ref_);
        lua_getfield(L, -1, name);
        lua_remove(L, -2);
    }

    script::Machine machine_;
    int main_ref_ = LUA_NOREF;
};

// Threads cannot share the state of the scripts, so each has its own.
const Generator& get_generator(const script::SharedScripts& scripts) {
    thread_local std::optional<Generator> generator;
    if (!generator || generator->get_scripts() != scripts) {
        generator.emplace(scripts);
    }
    return *generator;
}

} // namespace

std::vector<Kind> get_kinds(const script::SharedScripts& scripts) {
    return get_generator(scripts).read_kinds();
}

std::optional<Interior> make_interior(const script::SharedScripts& scripts,
                                      const Request& request) {
    return get_generator(scripts).generate(request);
}

std::vector<Interior> make_samples(const script::SharedScripts& scripts) {
    return get_generator(scripts).make_samples();
}

std::string_view get_script_types() {
    return R"(--!strict
-- The types that the scripts of dungeons use, from require("@dungeon").
-- `ersatsz-luaucheck --write` generates this file from
-- src/dungeon/interior.cpp, so make changes there. docs/dungeons.md explains
-- how dungeons are made.

-- Random numbers that are the same on every machine.
export type Chance = {
    -- Returns a whole number from 0 to `count` - 1.
    read choose_below: (self: Chance, count: number) -> number,
}

export type Request = {
    -- The name of one of the generator's kinds.
    read kind: string,
    -- The size of the envelope. All sizes and positions are in cells of half a
    -- metre: east, up and south. Positions are from its lowest corner.
    read size: vector,
    -- The middle of the bottom edge of the entrance, on the west side.
    read entrance: vector,
    -- The attempt to start with. The ones before it are known to fail.
    read first_attempt: number,
    -- Makes random numbers that depend only on the dungeon's seed and on
    -- `stream`, a whole number.
    read make_chance: (self: Request, stream: number) -> Chance,
}

export type Side = "east" | "south" | "west" | "north"

export type Box = { low: vector, size: vector }

-- Something solid that stands in the air. A ramp rises towards its high side.
export type Part = {
    shape: "box" | "ramp",
    low: vector,
    size: vector,
    high_side: Side?,
}

-- An object that is there at the start, with its first values.
export type Object = {
    kind: string,
    at: vector,
    values: { [string]: boolean | number | string | vector },
}

-- What is inside the envelope. Everything that is not air is rock.
export type Level = {
    -- The number of the attempt that worked.
    attempt: number,
    -- The air of each room and passage.
    spaces: { { Box } },
    parts: { Part },
    objects: { Object },
    -- The middle of the exit's foot, and one of the two sides that it faces.
    exit: { at: vector, side: Side }?,

    -- The rest is for tests.

    -- A walk that goes in, everywhere, and out of the exit.
    circuit: { vector },
    room_names: { string },
    -- Ways that must be closed: up each drop, and through each locked door.
    drops: { { from: vector, to: vector } },
    doors: { { from: vector, to: vector } },
}

export type Kind = {
    read name: string,
    -- The usual size of its envelope: columns east, floors, and columns south.
    read shape: vector,
}

-- assets/dungeon/main.luau returns this.
export type Generator = {
    read kinds: { read [number]: Kind },
    -- Returns nil if no attempt works out.
    generate: (request: Request) -> Level?,
    -- Returns each room design by itself, for tests.
    make_samples: () -> { Level },
}

return nil
)";
}

} // namespace dungeon
