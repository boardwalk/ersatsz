#include "dungeon/interior.h"

#include "chance/chance.h"
#include "logging/logging.h"
#include "lua.h"
#include "lualib.h"
#include "script/reader.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <ranges>
#include <string_view>
#include <type_traits>
#include <utility>

namespace dungeon {

namespace {

const logging::Tag kLog("dungeon");

constexpr int kChanceTag = 1;
constexpr int kLandTag = 2;
constexpr std::string_view kKindsFolder = "kinds/";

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

// The land is only there during the call that it is given to.
const Ground& get_ground(lua_State* L) {
    const auto* held = static_cast<const Ground**>(lua_touserdatatagged(L, 1, kLandTag));
    if (held == nullptr || *held == nullptr) {
        luaL_error(L, "the land can only be measured by the function that it was given to");
    }
    return **held;
}

world::Cell get_flat_cell(lua_State* L, int index) {
    const float* parts = luaL_checkvector(L, index);
    return {static_cast<std::int32_t>(std::floor(parts[0])), 0,
            static_cast<std::int32_t>(std::floor(parts[2]))};
}

int get_land_height(lua_State* L) {
    const Ground& ground = get_ground(L);
    lua_pushnumber(L, ground.get_height(static_cast<std::int32_t>(luaL_checknumber(L, 2)),
                                        static_cast<std::int32_t>(luaL_checknumber(L, 3))));
    return 1;
}

int measure_land(lua_State* L) {
    const std::array<double, 2> range =
        get_ground(L).measure(get_flat_cell(L, 2), get_flat_cell(L, 3));
    lua_pushnumber(L, range[0]);
    lua_pushnumber(L, range[1]);
    return 2;
}

int find_land_wall(lua_State* L) {
    lua_pushboolean(L, get_ground(L).has_wall(get_flat_cell(L, 2), get_flat_cell(L, 3)) ? 1 : 0);
    return 1;
}

int get_land_field(lua_State* L) {
    const std::string_view name = luaL_checkstring(L, 2);
    if (name == "get_height") {
        lua_pushcfunction(L, get_land_height, "get_height");
    } else if (name == "measure") {
        lua_pushcfunction(L, measure_land, "measure");
    } else if (name == "has_wall") {
        lua_pushcfunction(L, find_land_wall, "has_wall");
    } else if (name == "block") {
        lua_pushnumber(L, get_ground(L).get_block_size());
    } else {
        luaL_error(L, "the land has no %s", lua_tostring(L, 2));
    }
    return 1;
}

// Adds what only the scripts that make ground return.
class Reader : public script::Reader {
public:
    // `kind` is the name of the script.
    Reader(const script::Machine& machine, std::string_view kind, const char* function)
        : script::Reader(machine, kind, function), L(machine.get_state()) {}

    [[nodiscard]] Interior read_interior() const {
        return {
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

    [[nodiscard]] OutsideParts read_outside() const {
        return {
            .inside = read_field("inside", &Reader::read_optional_box),
            .parts = read_field("parts", &Reader::read_list<&Reader::read_part>),
            .holes = read_field("holes", &Reader::read_list<&Reader::read_box>),
            .blocked = read_field("blocked", &Reader::read_list<&Reader::read_box>),
            .entrance = read_field("entrance", &Reader::read_point),
            .objects = read_field("objects", &Reader::read_list<&Reader::read_object>),
            .values = read_field("values", &Reader::read_values),
        };
    }

    [[nodiscard]] Claim read_claim() const {
        const world::Cell size = read_field("size", &Reader::read_cell);
        const double uneven = read_field("uneven", &Reader::read_number);
        const double height = read_field("height", &Reader::read_number);
        const auto is_possible = [](double cells) { return cells >= 0.0 && cells < 65536.0; };
        if (size.x <= 0 || size.z <= 0 || !is_possible(uneven) || !is_possible(height)) {
            stop("has an impossible size");
        }
        return {
            .size = {size.x, size.z},
            .max_unevenness = static_cast<std::int32_t>(uneven),
            .height = static_cast<std::int32_t>(height),
        };
    }

    [[nodiscard]] std::vector<std::string> read_plans() const {
        return read_field("plans", &Reader::read_list<&Reader::read_text>);
    }

    template <auto kReadEach>
    [[nodiscard]] std::vector<std::invoke_result_t<decltype(kReadEach), const Reader&>>
    read_list() const {
        return script::Reader::read_list([this] { return (this->*kReadEach)(); });
    }

private:
    static constexpr std::array<std::string_view, 4> kSideNames = {
        "east",
        "south",
        "west",
        "north",
    };

    template <typename T, typename Owner>
    [[nodiscard]] T read_field(const char* name, T (Owner::*read)() const) const {
        return script::Reader::read_field(name, [&] { return (this->*read)(); });
    }

    [[nodiscard]] world::Vec3 read_vector() const {
        const std::array<float, 3> parts = read_parts();
        return {parts[0], parts[1], parts[2]};
    }

    // In cells, but it may be between them.
    [[nodiscard]] world::Vec3 read_point() const {
        const world::Vec3 read = read_vector();
        const auto is_near = [](float value) { return std::abs(value) < 65536.0F; };
        if (!is_near(read.x) || !is_near(read.y) || !is_near(read.z)) {
            stop("is too far away");
        }
        return read;
    }

    [[nodiscard]] world::Cell read_cell() const {
        const world::Vec3 read = read_point();
        const auto is_whole = [](float value) { return std::floor(value) == value; };
        if (!is_whole(read.x) || !is_whole(read.y) || !is_whole(read.z)) {
            stop("is not in whole cells");
        }
        return {static_cast<std::int32_t>(read.x), static_cast<std::int32_t>(read.y),
                static_cast<std::int32_t>(read.z)};
    }

    [[nodiscard]] world::Box read_optional_box() const {
        return lua_isnil(L, -1) ? world::Box() : read_box();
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
            stop("is no side: " + name);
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
            stop("has an unknown shape: " + shape);
        }
        return {.box = read_box()};
    }

    [[nodiscard]] PlacedObject read_object() const {
        PlacedObject object{
            .kind = read_field("kind", &Reader::read_text),
            .at = read_field("at", &Reader::read_point),
            .values = read_field("values", &Reader::read_values),
            .orientation = read_field("angles", &Reader::read_orientation),
        };
        for (const auto& [name, value] : object.values) {
            if (std::ranges::contains(kEngineValues, name)) {
                stop(std::format("is a {} with the value {}, which the engine sets itself",
                                 object.kind, name));
            }
        }
        return object;
    }

    [[nodiscard]] world::Orientation read_orientation() const {
        if (lua_isnil(L, -1)) {
            return {};
        }
        const auto read_angle = [&](const char* name) {
            return static_cast<float>(
                read_optional_field(name, [&] { return read_number(); }).value_or(0.0));
        };
        return world::make_orientation(read_angle("yaw"), read_angle("pitch"), read_angle("roll"));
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
                stop("has an unsuitable value: " + name);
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
            .middle = read_field("middle", &Reader::read_point),
            .orientation = read_field("angles", &Reader::read_orientation),
            .to = read_field("to", &Reader::read_optional_point),
            .to_orientation = read_field("to_angles", &Reader::read_orientation),
        };
    }

    [[nodiscard]] std::optional<world::Vec3> read_optional_point() const {
        return lua_isnil(L, -1) ? std::nullopt : std::optional(read_point());
    }

    [[nodiscard]] std::array<world::Cell, 2> read_pair() const {
        return {read_field("from", &Reader::read_cell), read_field("to", &Reader::read_cell)};
    }

    lua_State* L;
};

// Everything that stands outside must be on the ground that the object claims.
void check_claim(const script::Machine& machine, const Request& request,
                 const OutsideParts& outside) {
    const auto is_within = [&request](const world::Box& box) {
        return box.low.x >= 0 && box.low.z >= 0 && box.size.x >= 0 && box.size.z >= 0 &&
               box.low.x + box.size.x <= request.size.x && box.low.z + box.size.z <= request.size.z;
    };
    const world::Cell rooms = outside.inside.size;
    const bool has_rooms = rooms.x > 0 && rooms.y > 0 && rooms.z > 0;
    const bool is_good = is_within(outside.inside) &&
                         std::ranges::all_of(outside.holes, is_within) &&
                         std::ranges::all_of(outside.parts, is_within, &Part::box) &&
                         (has_rooms || rooms == world::Cell());
    if (!is_good) {
        machine.stop(
            std::format("a {} puts something outside the ground that it claims", request.kind));
    }
}

} // namespace

Designer::Designer(script::SharedCompiled scripts)
    : machine_(kLog, std::move(scripts), {"@dungeon", "@sim"}) {
    lua_State* L = machine_.get_state();
    lua_createtable(L, 0, 1);
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, choose_below, "choose_below");
    lua_setfield(L, -2, "choose_below");
    lua_setreadonly(L, -1, 1);
    lua_setfield(L, -2, "__index");
    lua_setreadonly(L, -1, 1);
    lua_setuserdatametatable(L, kChanceTag);
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, get_land_field, "index");
    lua_setfield(L, -2, "__index");
    lua_setreadonly(L, -1, 1);
    lua_setuserdatametatable(L, kLandTag);
    // The kinds that have ground are those with a function for what stands outside.
    lua_createtable(L, 0, 1);
    for (const std::string& path : machine_.get_scripts() | std::views::keys) {
        if (!path.starts_with(kKindsFolder) || path.rfind('/') + 1 != kKindsFolder.size()) {
            continue;
        }
        machine_.run(path);
        if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "get_outside");
            const bool has_ground = lua_isfunction(L, -1);
            lua_pop(L, 1);
            if (has_ground) {
                lua_setfield(L, -2, path.substr(kKindsFolder.size()).c_str());
                continue;
            }
        }
        lua_pop(L, 1);
    }
    kinds_ref_ = lua_ref(L, -1);
    lua_pop(L, 1);
}

std::vector<Kind> Designer::read_kinds() const {
    lua_State* L = machine_.get_state();
    lua_getref(L, kinds_ref_);
    std::vector<Kind> kinds;
    for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1)) {
        kinds.push_back({
            .name = lua_tostring(L, -2),
            .plans = Reader(machine_, lua_tostring(L, -2), "plans").read_plans(),
        });
    }
    lua_pop(L, 1);
    std::ranges::sort(kinds, {}, &Kind::name);
    return kinds;
}

std::optional<Claim> Designer::read_claim(std::string_view kind, std::string_view plan) const {
    lua_State* L = machine_.get_state();
    if (!push_function(kind, "get_claim")) {
        return std::nullopt;
    }
    lua_pushlstring(L, plan.data(), plan.size());
    machine_.call(1, 1);
    const Claim claim = Reader(machine_, kind, "get_claim").read_claim();
    lua_pop(L, 1);
    return claim;
}

std::optional<Design> Designer::make_design(const Request& request, const Ground& ground,
                                            bool with_inside) const {
    lua_State* L = machine_.get_state();
    lua_createtable(L, 0, 3);
    const int place = lua_gettop(L);
    lua_pushlstring(L, request.plan.data(), request.plan.size());
    lua_setfield(L, -2, "plan");
    push_cell(L, world::make_cell(request.size));
    lua_setfield(L, -2, "size");
    lua_pushlightuserdata(L, std::bit_cast<void*>(request.seed));
    lua_pushcclosure(L, make_chance, "make_chance", 1);
    lua_setfield(L, -2, "make_chance");
    auto* land =
        static_cast<const Ground**>(lua_newuserdatatagged(L, sizeof(const Ground*), kLandTag));
    *land = &ground;
    lua_getuserdatametatable(L, kLandTag);
    lua_setmetatable(L, -2);
    if (!push_function(request.kind, "get_outside")) {
        lua_pop(L, 2);
        return std::nullopt;
    }
    lua_pushvalue(L, place);
    lua_pushvalue(L, place + 1);
    machine_.call(2, 1);
    *land = nullptr;
    std::optional<Design> design;
    if (!lua_isnil(L, -1)) {
        design = Design{
            .outside = Reader(machine_, request.kind, "get_outside").read_outside(),
            .has_rooms = false,
            .interior = std::nullopt,
        };
        check_claim(machine_, request, design->outside);
        design->has_rooms = design->outside.inside.size != world::Cell();
        if (design->has_rooms && with_inside && push_function(request.kind, "get_inside")) {
            lua_pushvalue(L, place);
            lua_pushvalue(L, place + 2);
            machine_.call(2, 1);
            if (!lua_isnil(L, -1)) {
                design->interior = Reader(machine_, request.kind, "get_inside").read_interior();
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 3);
    return design;
}

std::vector<Interior> Designer::make_samples() const {
    lua_State* L = machine_.get_state();
    std::vector<Interior> samples;
    for (const Kind& kind : read_kinds()) {
        if (!push_function(kind.name, "make_samples")) {
            continue;
        }
        machine_.call(0, 1);
        samples.append_range(
            Reader(machine_, kind.name, "make_samples").read_list<&Reader::read_interior>());
        lua_pop(L, 1);
    }
    return samples;
}

bool Designer::push_function(std::string_view kind, const char* name) const {
    lua_State* L = machine_.get_state();
    lua_getref(L, kinds_ref_);
    lua_pushlstring(L, kind.data(), kind.size());
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, name);
        if (lua_isfunction(L, -1)) {
            lua_replace(L, -3);
            lua_pop(L, 1);
            return true;
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 2);
    return false;
}

std::string_view get_script_types() {
    return R"(--!strict
-- The types that scripts which make ground use, from require("@dungeon").
-- `ersatsz-luaucheck --write` generates this file from
-- src/dungeon/interior.cpp, so make changes there. docs/dungeons.md explains
-- how dungeons are made.

-- Random numbers that are the same on every machine.
export type Chance = {
    -- Returns a whole number from 0 to `count` - 1.
    read choose_below: (self: Chance, count: number) -> number,
}

-- What a script is asked to make ground for. All sizes and positions are in cells of
-- half a metre: east, up and south. Positions are from the object that brings the ground,
-- which lies on the ground at the lowest corner of what it claims.
export type Place = {
    read plan: string,
    -- The ground that the object claims, east and south of it.
    read size: vector,
    -- Makes random numbers that depend only on the object's seed and on `stream`, a
    -- whole number.
    read make_chance: (self: Place, stream: number) -> Chance,
}

-- The land around the object, which only the function that is given it can measure.
-- Heights are in cells above the object, and may be between cells.
export type Land = {
    -- The size of the blocks that the land is drawn in. A hole must be made of whole ones.
    read block: number,
    read get_height: (self: Land, east: number, south: number) -> number,
    -- Returns the lowest and highest of the surface, over the whole blocks that the
    -- area touches. Only east and south count in the two corners.
    read measure: (self: Land, low: vector, high: vector) -> (number, number),
    -- Returns true if there is a wall of rock in the area.
    read has_wall: (self: Land, low: vector, high: vector) -> boolean,
}

-- The ground that a plan needs: its size east and south, how much the ground under it
-- may rise, and how high it stands above the ground.
export type Claim = {
    size: vector,
    uneven: number,
    height: number,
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

-- In radians, as in `sim:make_orientation`.
export type Angles = { yaw: number?, pitch: number?, roll: number? }

-- An object that is there at the start, with its first values. It may be between cells.
export type Object = {
    kind: string,
    at: vector,
    values: { [string]: boolean | number | string | vector },
    angles: Angles?,
}

-- What stands outside, on the ground that the object claims. Making it must be quick.
export type Outside = {
    -- The box that the rooms are cut out of, if it has any.
    inside: Box?,
    parts: { Part },
    -- Air that is cut out of the land, open to the sky.
    holes: { Box },
    -- What a walker has to go round. Only east and south count.
    blocked: { Box },
    -- Where a walk to it ends.
    entrance: vector,
    objects: { Object },
    -- Values for the object that brings it.
    values: { [string]: boolean | number | string | vector },
}

-- The rooms. Positions are from the lowest corner of the box that they are cut out of.
-- Everything in it that is not air is rock.
export type Level = {
    -- The air of each room and passage.
    spaces: { { Box } },
    parts: { Part },
    objects: { Object },
    -- The middle of the exit's opening and how it is turned, and the same for the foot of
    -- where it leads. Forward is the way through, and both may be between cells.
    exit: { middle: vector, angles: Angles?, to: vector?, to_angles: Angles? }?,

    -- The rest is for tests.

    -- A walk that goes in, everywhere, and out of the exit.
    circuit: { vector },
    room_names: { string },
    -- Ways that must be closed: up each drop, and through each locked door.
    drops: { { from: vector, to: vector } },
    doors: { { from: vector, to: vector } },
}

-- A kind of object brings ground if its script also has these. The same place and land
-- must always give the same ground, because only they are saved and sent.
export type Ground = {
    -- The names of the plans that it knows.
    read plans: { string },
    get_claim: (plan: string) -> Claim,
    -- Returns nil if the ground is unsuitable.
    get_outside: (place: Place, land: Land) -> Outside?,
    -- Returns nil if no attempt works out. `outside` is what get_outside returned. Only
    -- asked if that has a box for rooms.
    get_inside: ((place: Place, outside: Outside) -> Level?)?,
    -- Returns each room design by itself, for tests.
    make_samples: (() -> { Level })?,
}

return nil
)";
}

} // namespace dungeon
