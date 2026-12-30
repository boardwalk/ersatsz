#include "game/planner.h"

#include "land/land.h"
#include "logging/logging.h"
#include "lua.h"
#include "lualib.h"
#include "script/machine.h"
#include "sim/script_functions.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace game {

namespace {

const logging::Tag kLog("game.planner");

// The tags of the userdata types passed to the script.
constexpr int kPositionTag = 1;
constexpr int kPlayerTag = 2;
constexpr int kPlaceTag = 3;
constexpr int kSpotTag = 4;

// In metres. Players walk there, and all the land within it is searched.
constexpr double kMaxSearchDistance = 4000.0;
constexpr double kMaxWaitSeconds = 3600.0;
// Nothing is placed this near a player, in cells.
constexpr std::int32_t kPlayerReach = 16;

std::int32_t convert_to_cells(double metres) {
    return static_cast<std::int32_t>(std::lround(std::clamp(metres, 0.0, kMaxSearchDistance) *
                                                 static_cast<double>(world::kCellsPerMetre)));
}

template <typename T> void push(lua_State* L, int tag, T value) {
    void* made = lua_newuserdatatagged(L, sizeof(T), tag);
    new (made) T(std::move(value));
    lua_getuserdatametatable(L, tag);
    lua_setmetatable(L, -2);
}

template <typename T> T& get_value(lua_State* L, int index, int tag, const char* what) {
    void* data = lua_touserdatatagged(L, index, tag);
    if (data == nullptr) {
        luaL_error(L, "expected %s as an argument", what);
    }
    return *static_cast<T*>(data);
}

const world::Position& get_position_at(lua_State* L, int index) {
    return get_value<world::Position>(L, index, kPositionTag, "a position");
}

void push_position(lua_State* L, const world::Position& at) {
    push(L, kPositionTag, at);
}

// `height` is in cells.
world::Position get_middle(const world::Area& over, std::int32_t height) {
    return world::make_position(
        {over.low.x + (over.size.x / 2), height, over.low.z + (over.size.z / 2)});
}

// Horizontal distance in metres.
double get_distance(const world::Position& from, const world::Position& to) {
    const world::Vec3 way = world::get_offset(from, to);
    return std::hypot(static_cast<double>(way.x), static_cast<double>(way.z));
}

struct Square {
    world::Cell low;
    world::Cell high;
};
Square make_square(world::Cell middle, std::int32_t reach) {
    return {
        .low = {middle.x - reach, 0, middle.z - reach},
        .high = {middle.x + reach + 1, 0, middle.z + reach + 1},
    };
}

places::Placement make_placement(const places::Spot& spot) {
    return {
        .kind = spot.want.kind,
        .plan = spot.want.plan,
        .area = spot.room.area,
        .seed = places::make_place_seed(spot.room.area),
    };
}

bool is_inside(const world::Box& box, world::Cell at) {
    const world::Cell in = at - box.low;
    return in.x >= 0 && in.x < box.size.x && in.y >= 0 && in.y < box.size.y && in.z >= 0 &&
           in.z < box.size.z;
}

} // namespace

// The functions the script can call.
struct Planner::ScriptApi {
    static Planner& get_planner(lua_State* L) {
        return *static_cast<Planner*>(lua_callbacks(L)->userdata);
    }

    // object.NAME
    static int read_object_field(lua_State* L) {
        const sim::Value value =
            get_planner(L).access_.read_object(sim::get_object(L, 1), luaL_checkstring(L, 2));
        if (const auto* position = std::get_if<world::Position>(&value)) {
            push_position(L, *position);
        } else {
            sim::push_value(L, value);
        }
        return 1;
    }

    static int get_player_field(lua_State* L) {
        const auto player = get_value<sim::CharacterId>(L, 1, kPlayerTag, "a player");
        const std::string_view name = luaL_checkstring(L, 2);
        const std::optional<world::Position> position =
            get_planner(L).access_.find_position(player);
        if (!position) {
            luaL_error(L, "the player has left");
        }
        if (name == "at") {
            push_position(L, *position);
        } else if (name == "character") {
            sim::push_object(L, player);
        } else if (name == "inside") {
            const world::Cell at = world::get_cell(*position);
            const Square here = make_square(at, 0);
            const std::vector<const places::KnownPlace*> over =
                get_planner(L).access_.get_places().find_in_area(here.low, here.high);
            const auto in = std::ranges::find_if(over, [&](const places::KnownPlace* place) {
                return place->made && is_inside(place->made->outside.inside, at);
            });
            if (in == over.end()) {
                lua_pushnil(L);
            } else {
                push(L, kPlaceTag, (*in)->id);
            }
        } else {
            luaL_error(L, "a player has no %s", lua_tostring(L, 2));
        }
        return 1;
    }

    static int get_place_field(lua_State* L) {
        const auto id = get_value<sim::ObjectId>(L, 1, kPlaceTag, "a place");
        const std::string_view name = luaL_checkstring(L, 2);
        const Planner& planner = get_planner(L);
        const places::KnownPlace* place = planner.access_.get_places().find_or_load(id);
        if (place == nullptr) {
            luaL_error(L, "the place does not exist any more");
        }
        if (name == "object") {
            sim::push_object(L, id);
        } else if (name == "plan") {
            lua_pushstring(L, place->placement.plan.c_str());
        } else if (name == "at") {
            push_position(L, planner.get_middle(*place));
        } else if (name == "entrance") {
            const std::optional<dungeon::Outside> outside =
                place->made ? std::optional(place->made->outside)
                            : places::make_outside(*planner.dungeons_, planner.access_.get_land(),
                                                   place->placement);
            if (!outside) {
                luaL_error(L, "the place cannot be made");
            }
            push_position(L, outside->entrance);
        } else {
            luaL_error(L, "a place has no %s", lua_tostring(L, 2));
        }
        return 1;
    }

    static int get_spot_field(lua_State* L) {
        const places::Spot& spot =
            get_value<std::shared_ptr<SpotState>>(L, 1, kSpotTag, "a spot")->spot;
        const std::string_view name = luaL_checkstring(L, 2);
        if (name == "plan") {
            lua_pushlstring(L, spot.want.plan.data(), spot.want.plan.size());
        } else if (name == "at") {
            push_position(
                L, game::get_middle(spot.room.area,
                                    world::divide_down(spot.room.highest, world::kStepsPerCell)));
        } else if (name == "noticed") {
            lua_pushnumber(L, static_cast<double>(spot.noticed_seconds));
        } else if (name == "seen") {
            lua_pushboolean(L, spot.is_in_sight ? 1 : 0);
        } else if (name == "east") {
            lua_pushnumber(L, static_cast<double>(spot.east) /
                                  static_cast<double>(world::kCellsPerMetre));
        } else if (name == "uneven") {
            lua_pushnumber(L, static_cast<double>(spot.room.highest - spot.room.lowest) /
                                  static_cast<double>(world::kStepsPerMetre));
        } else {
            luaL_error(L, "a spot has no %s", lua_tostring(L, 2));
        }
        return 1;
    }

    static int find_near(lua_State* L) {
        const world::Position at = get_position_at(L, 2);
        const double metres = std::clamp(luaL_checknumber(L, 3), 0.0, kMaxSearchDistance);
        const Planner& planner = get_planner(L);
        places::Places& places = planner.access_.get_places();
        const Square area = make_square(world::get_cell(at), convert_to_cells(metres));
        static_cast<void>(places.load_area(area.low, area.high));
        std::vector<std::pair<double, sim::ObjectId>> found;
        for (const places::KnownPlace* place : places.find_in_area(area.low, area.high)) {
            if (const double distance = get_distance(at, planner.get_middle(*place));
                distance <= metres) {
                found.emplace_back(distance, place->id);
            }
        }
        std::ranges::sort(found);
        lua_createtable(L, static_cast<int>(found.size()), 0);
        for (const auto& [index, place] : std::views::enumerate(found)) {
            push(L, kPlaceTag, place.second);
            lua_rawseti(L, -2, static_cast<int>(index) + 1);
        }
        return 1;
    }

    static int find_spots(lua_State* L) {
        Planner& planner = get_planner(L);
        const char* kind = luaL_checkstring(L, 2);
        luaL_checktype(L, 3, LUA_TTABLE);
        std::vector<places::Want> wants;
        for (int i = 1; i <= lua_objlen(L, 3); ++i) {
            lua_rawgeti(L, 3, i);
            const char* plan = luaL_checkstring(L, -1);
            std::optional<places::Want> want = places::find_want(*planner.dungeons_, kind, plan);
            if (!want) {
                luaL_error(L, "no kind %s brings ground with the plan %s", kind, plan);
            }
            wants.push_back(*std::move(want));
            lua_pop(L, 1);
        }
        const world::Cell from = world::get_cell(get_position_at(L, 4));
        const std::int32_t nearest = convert_to_cells(luaL_checknumber(L, 5));
        const std::int32_t furthest = std::max(nearest, convert_to_cells(luaL_checknumber(L, 6)));
        // Anything further away cannot get in the way.
        const Square area = make_square(from, 2 * furthest);
        std::vector<world::Area> occupied =
            planner.access_.get_places().get_areas(area.low, area.high);
        for (const sim::CharacterId number : planner.access_.get_players()) {
            if (const auto position = planner.access_.find_position(number)) {
                // Nothing should appear on top of somebody.
                const Square around = make_square(world::get_cell(*position), kPlayerReach);
                occupied.push_back({
                    .low = get_flat(around.low),
                    .size = get_flat(around.high - around.low),
                });
            }
        }
        places::SpotSearch search{
            .land = planner.access_.get_land(),
            .wants = std::move(wants),
            .from = from,
            .min_distance = nearest,
            .max_distance = furthest,
            .occupied = std::move(occupied),
            .viewpoints =
                planner.access_.find_remembered(from, furthest + places::kMaxNoticeDistance),
            .most_noticed_seconds =
                static_cast<float>(luaL_optnumber(L, 7, std::numeric_limits<double>::infinity())),
        };
        planner.turn_->pending =
            work::start_task([search = std::move(search)] { return search.find_spots(); });
        return lua_yield(L, 0);
    }

    static int find_way(lua_State* L) {
        Planner& planner = get_planner(L);
        const world::Cell from = world::get_cell(get_position_at(L, 2));
        const std::shared_ptr<SpotState> spot =
            get_value<std::shared_ptr<SpotState>>(L, 3, kSpotTag, "a spot");
        const world::Cell middle = world::get_cell(game::get_middle(spot->spot.room.area, 0));
        const std::int32_t distance =
            std::max(std::abs(middle.x - from.x), std::abs(middle.z - from.z));
        const Square area =
            make_square(from, 2 * std::min(distance, convert_to_cells(kMaxSearchDistance)));
        places::Places& places = planner.access_.get_places();
        static_cast<void>(places.load_area(area.low, area.high));
        std::vector<places::Placement> others;
        for (const places::KnownPlace* other : places.find_in_area(area.low, area.high)) {
            others.push_back(other->placement);
        }
        planner.turn_->way_target = spot;
        planner.turn_->pending =
            work::start_task([land = planner.access_.get_land(), from,
                              placement = make_placement(spot->spot), dungeons = planner.dungeons_,
                              others = std::move(others)] -> std::optional<dungeon::Outside> {
                std::vector<world::Area> obstacles;
                for (const places::Placement& other : others) {
                    if (const auto there = places::make_outside(*dungeons, land, other)) {
                        obstacles.append_range(there->blocked);
                    }
                }
                std::optional<dungeon::Outside> outside =
                    places::make_outside(*dungeons, land, placement);
                return outside && places::find_way(land, from, *outside, obstacles) ? outside
                                                                                    : std::nullopt;
            });
        return lua_yield(L, 0);
    }

    static int fill_spot(lua_State* L) {
        Planner& planner = get_planner(L);
        SpotState& held = *get_value<std::shared_ptr<SpotState>>(L, 2, kSpotTag, "a spot");
        const std::optional<sim::ObjectId> id = planner.fill_spot(held);
        if (id) {
            push(L, kPlaceTag, *id);
        } else {
            lua_pushnil(L);
        }
        return 1;
    }

    static int get_players(lua_State* L) {
        const std::vector<sim::CharacterId> players = get_planner(L).access_.get_players();
        lua_createtable(L, static_cast<int>(players.size()), 0);
        for (const auto& [index, player] : std::views::enumerate(players)) {
            push(L, kPlayerTag, player);
            lua_rawseti(L, -2, static_cast<int>(index) + 1);
        }
        return 1;
    }

    static int find_free_beside(lua_State* L) {
        push_position(L, get_planner(L).access_.find_free_beside(
                             get_value<sim::CharacterId>(L, 2, kPlayerTag, "a player")));
        return 1;
    }

    static int get_given_start(lua_State* L) {
        if (const auto start = get_planner(L).access_.get_given_start()) {
            push_position(L, *start);
        } else {
            lua_pushnil(L);
        }
        return 1;
    }

    // Stops a position off the world.
    static std::int32_t get_map_cell(lua_State* L, int index) {
        constexpr double kFurthest = world::kCellsAround / 2.0;
        const double cells = luaL_checknumber(L, index) * world::kCellsPerMetre;
        if (!(std::abs(cells) < kFurthest)) {
            luaL_error(L, "there is no land that far from the middle of the map");
        }
        return static_cast<std::int32_t>(std::lround(cells));
    }

    static int get_land_position(lua_State* L) {
        const world::Cell cell(get_map_cell(L, 2), 0, get_map_cell(L, 3));
        const std::int32_t ground =
            land::get_ground_height(get_planner(L).access_.get_land(), world::make_position(cell));
        push_position(L,
                      world::make_position(
                          {cell.x, world::divide_down(ground, world::kStepsPerCell) + 1, cell.z}));
        return 1;
    }

    static int get_height(lua_State* L) {
        const std::int32_t ground =
            land::get_ground_height(get_planner(L).access_.get_land(), get_position_at(L, 2));
        lua_pushnumber(L, static_cast<double>(ground) / static_cast<double>(world::kStepsPerMetre));
        return 1;
    }

    static int choose_number(lua_State* L) {
        const int least = luaL_checkinteger(L, 2);
        const int most = luaL_checkinteger(L, 3);
        if (least > most) {
            luaL_error(L, "there is no number from %d to %d", least, most);
        }
        lua_pushnumber(L, get_planner(L).chance_.choose_between(least, most));
        return 1;
    }

    // `type` and `about` go into the generated type file.
    struct Function {
        const char* name;
        lua_CFunction function;
        const char* type;
        std::string_view about;
    };
    static constexpr std::array<Function, 10> kFunctions = {
        Function{
            .name = "find_near",
            .function = find_near,
            .type = "(self: World, at: Position, metres: number) -> { Place }",
            .about = "Returns the places within a distance, nearest first.",
        },
        Function{
            .name = "find",
            .function = find_spots,
            .type =
                "(self: World, kind: string, plans: { string }, from: Position, nearest: number, "
                "furthest: number, most_noticed: number?) -> { Spot }",
            .about = "Returns the spots where an object of this kind could go with one of its "
                     "plans, between\n"
                     "two distances in metres. The script of the kind says how much ground each "
                     "plan needs.\n"
                     "`noticed` is only right up to `most_noticed`, which saves time in hills.\n"
                     "This is slow: the turn waits for it, but the game goes on.",
        },
        Function{
            .name = "can_walk",
            .function = find_way,
            .type = "(self: World, from: Position, spot: Spot) -> boolean",
            .about = "Returns true if the player could walk to the spot. Slow, like find.",
        },
        Function{
            .name = "place",
            .function = fill_spot,
            .type = "(self: World, spot: Spot) -> Place?",
            .about = "Makes the object that the spot was found for, which brings its ground. "
                     "Returns nil if the\n"
                     "ground is unsuitable or something else has been placed there since.",
        },
        Function{
            .name = "get_players",
            .function = get_players,
            .type = "(self: World) -> { Player }",
            .about = "Returns everyone who is in the world, longest first.",
        },
        Function{
            .name = "find_free_beside",
            .function = find_free_beside,
            .type = "(self: World, player: Player) -> Position",
            .about = "Returns the nearest free position to a player that one can walk to from "
                     "there.",
        },
        Function{
            .name = "get_given_start",
            .function = get_given_start,
            .type = "(self: World) -> Position?",
            .about = "Returns where new players start if the program was told, with --start.",
        },
        Function{
            .name = "get_land_position",
            .function = get_land_position,
            .type = "(self: World, east: number, south: number) -> Position",
            .about = "Returns a position on the ground, in metres from the middle of the map.",
        },
        Function{
            .name = "get_height",
            .function = get_height,
            .type = "(self: World, at: Position) -> number",
            .about = "Returns the height of the ground in metres above the sea.",
        },
        Function{
            .name = "choose_number",
            .function = choose_number,
            .type = "(self: World, least: number, most: number) -> number",
            .about = "Returns a random whole number, including both ends.",
        },
    };
};

std::string Planner::get_script_types() {
    std::string types = R"(--!strict
-- The types that the planner's script uses, from require("@planner").
-- `ersatsz-luaucheck --write` generates this file from src/game/planner.cpp,
-- so make changes there.

local types = require("@sim")

-- A position in the world. Scripts can pass it on but not look inside: the
-- field does not exist, and only keeps other tables from being accepted.
export type Position = types.Position

-- An object, as the scripts of kinds see others. It only has values while it is awake.
export type Object = types.Object

-- A place that is in the world.
export type Place = {
    -- The object that brought it.
    read object: Object,
    -- The plan of its dungeon.
    read plan: string,
    -- The middle of the place.
    read at: Position,
    -- Where a walk to it ends.
    read entrance: Position,
}

-- Ground where a place could go.
export type Spot = {
    -- The plan that fits here.
    read plan: string,
    -- The middle of the spot.
    read at: Position,
    -- How many seconds players have seen this ground empty, or 100,000 if
    -- one can see it now.
    read noticed: number,
    -- True if its top can be seen from the position searched from.
    read seen: boolean,
    -- How many metres east of that position its middle is.
    read east: number,
    -- The difference in metres between its highest and lowest ground.
    read uneven: number,
}

-- Fields give their current values, which can change while a turn waits.
export type Player = {
    read at: Position,
    read character: Object,
    -- The place that the player is inside, if any.
    read inside: Place?,
}

export type World = {
)";
    for (const ScriptApi::Function& function : ScriptApi::kFunctions) {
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

-- The script returns one of these.
export type Planner = {
    -- Runs a player's turn. Returns the seconds until their next one, which
    -- is 1 if omitted.
    step: (player: Player, world: World) -> number?,
    -- Returns where a new player starts, who is not in the world yet. Everyone waits for
    -- this, and what it places is there at once.
    start: (world: World) -> Position,
}

return nil
)";
    return types;
}

Planner::Planner(WorldAccess& access, script::SharedScripts scripts,
                 dungeon::SharedGenerator dungeons)
    : access_(access), dungeons_(std::move(dungeons)),
      machine_(std::make_unique<script::Machine>(
          kLog, std::make_shared<const script::CompiledScripts>(std::move(scripts)),
          std::vector<std::string>{"@planner", "@sim"})) {
    load_script();
}

Planner::~Planner() {
    turn_.reset();
}

// On the ground.
world::Position Planner::get_middle(const places::KnownPlace& place) const {
    const world::Position middle = game::get_middle(place.placement.area, 0);
    return game::get_middle(place.placement.area,
                            world::divide_down(land::get_ground_height(access_.get_land(), middle),
                                               world::kStepsPerCell));
}

std::optional<sim::ObjectId> Planner::fill_spot(SpotState& held) {
    const world::Area& area = held.spot.room.area;
    const places::Placement placement = make_placement(held.spot);
    const world::FlatCell margin{places::kMinGap, places::kMinGap};
    const world::Cell low = world::make_cell(area.low - margin);
    if (!access_.get_places()
             .get_areas(low, world::make_cell(area.low + area.size + margin))
             .empty()) {
        return std::nullopt;
    }
    if (!held.outside) {
        held.outside = places::make_outside(*dungeons_, access_.get_land(), placement);
    }
    if (!held.outside) {
        return std::nullopt;
    }
    const sim::ObjectId id = access_.add_place(placement, *held.outside);
    logging::log_info(kLog, "placed the {} {} with the plan {}, on ground in view for {:.0f} s",
                      placement.kind, id, placement.plan, held.spot.noticed_seconds);
    return id;
}

void Planner::load_script() {
    lua_State* L = machine_->get_state();
    lua_callbacks(L)->userdata = this;
    sim::add_object_fields(L, ScriptApi::read_object_field);
    lua_setuserdatadtor(L, kSpotTag, [](lua_State* /*L*/, void* spot) {
        static_cast<std::shared_ptr<SpotState>*>(spot)->~shared_ptr();
    });
    const auto indexed = std::to_array<std::pair<int, lua_CFunction>>({
        {kPlayerTag, ScriptApi::get_player_field},
        {kPlaceTag, ScriptApi::get_place_field},
        {kSpotTag, ScriptApi::get_spot_field},
    });
    for (const auto& [tag, index] : indexed) {
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, index, "index");
        lua_setfield(L, -2, "__index");
        lua_setreadonly(L, -1, 1);
        lua_setuserdatametatable(L, tag);
    }
    lua_createtable(L, 0, 0);
    lua_setreadonly(L, -1, 1);
    lua_setuserdatametatable(L, kPositionTag);
    lua_createtable(L, 0, static_cast<int>(ScriptApi::kFunctions.size()));
    for (const ScriptApi::Function& function : ScriptApi::kFunctions) {
        lua_pushcfunction(L, function.function, function.name);
        lua_setfield(L, -2, function.name);
    }
    lua_setreadonly(L, -1, 1);
    world_ref_ = lua_ref(L, -1);
    lua_pop(L, 1);

    machine_->run(std::string(kScript));
    if (!lua_istable(L, -1)) {
        machine_->stop("planner.luau does not return a table");
    }
    const auto get_function = [&](const char* name) {
        lua_getfield(L, -1, name);
        if (!lua_isfunction(L, -1)) {
            machine_->stop(std::string("planner.luau has no function ") + name);
        }
        const int ref = lua_ref(L, -1);
        lua_pop(L, 1);
        return ref;
    };
    step_ref_ = get_function("step");
    start_ref_ = get_function("start");
    lua_settop(L, 0);
}

void Planner::start_turn(int function_ref, std::optional<sim::CharacterId> player) {
    lua_State* thread = lua_newthread(machine_->get_state());
    turn_ = std::make_unique<Turn>(Turn{
        .player = player.value_or(sim::CharacterId()),
        .thread = thread,
        .ref = lua_ref(machine_->get_state(), -1),
        .pending = {},
        .way_target = nullptr,
        .start = {},
    });
    lua_pop(machine_->get_state(), 1);
    lua_getref(thread, function_ref);
    if (player) {
        push(thread, kPlayerTag, *player);
    }
    lua_getref(thread, world_ref_);
    resume(player ? 2 : 1);
}

// Runs the script until it finishes or waits. `values` is how many it has on
// its stack.
void Planner::resume(int values) {
    lua_State* thread = turn_->thread;
    if (!machine_->resume(thread, values)) {
        return;
    }
    if (!turn_->player) {
        const void* start = lua_touserdatatagged(thread, -1, kPositionTag);
        if (start == nullptr) {
            machine_->stop("start in planner.luau must return a position");
        }
        turn_->start = *static_cast<const world::Position*>(start);
        lua_unref(machine_->get_state(), turn_->ref);
        turn_->thread = nullptr;
        return;
    }
    end_turn(lua_gettop(thread) > 0 && lua_isnumber(thread, -1) != 0 ? lua_tonumber(thread, -1)
                                                                     : 1.0);
}

void Planner::end_turn(double wait) {
    lua_unref(machine_->get_state(), turn_->ref);
    next_turns_[turn_->player] = access_.get_world_time() + std::clamp(wait, 1.0, kMaxWaitSeconds);
    turn_->thread = nullptr;
}

bool Planner::is_ready() const {
    const auto done = [](const auto& waits) {
        using Waits = std::decay_t<decltype(waits)>;
        if constexpr (std::is_same_v<Waits, std::monostate>) {
            return true;
        } else {
            return waits.is_ready();
        }
    };
    return std::visit(done, turn_->pending);
}

// Blocks if the background work is not finished.
void Planner::continue_turn() {
    lua_State* L = turn_->thread;
    auto waits = std::exchange(turn_->pending, std::monostate());
    if (auto* found = std::get_if<Spots>(&waits)) {
        const std::vector<places::Spot> spots = found->take();
        lua_createtable(L, static_cast<int>(spots.size()), 0);
        for (const auto& [index, spot] : std::views::enumerate(spots)) {
            push(L, kSpotTag, std::make_shared<SpotState>(SpotState{.spot = spot, .outside = {}}));
            lua_rawseti(L, -2, static_cast<int>(index) + 1);
        }
    } else if (auto* way = std::get_if<Way>(&waits)) {
        const std::shared_ptr<SpotState> to = std::exchange(turn_->way_target, nullptr);
        std::optional<dungeon::Outside> outside = way->take();
        lua_pushboolean(L, outside ? 1 : 0);
        if (outside) {
            to->outside = std::move(outside);
        }
    }
    resume(1);
}

void Planner::run_tick() {
    std::erase_if(abandoned_, [](const auto& waits) {
        const auto* spots = std::get_if<Spots>(&waits);
        const auto* way = std::get_if<Way>(&waits);
        return (spots == nullptr || spots->is_ready()) && (way == nullptr || way->is_ready());
    });
    if (!turn_) {
        std::optional<std::pair<double, sim::CharacterId>> next;
        const double now = access_.get_world_time();
        for (const sim::CharacterId player : access_.get_players()) {
            const std::pair due(next_turns_[player], player);
            if (due.first <= now && (!next || due < *next)) {
                next = due;
            }
        }
        if (!next) {
            return;
        }
        start_turn(step_ref_, next->second);
    } else if (is_ready()) {
        continue_turn();
    }
    if (turn_ && turn_->thread == nullptr) {
        turn_.reset();
    }
}

void Planner::finish_turn() {
    while (turn_ && turn_->thread != nullptr) {
        continue_turn();
    }
}

world::Position Planner::find_start(std::uint64_t seed) {
    // One turn runs at a time.
    finish_turn();
    chance_ = chance::Stream(chance::scramble(seed));
    start_turn(start_ref_, std::nullopt);
    finish_turn();
    const std::unique_ptr<Turn> done = std::exchange(turn_, nullptr);
    return done->start;
}

void Planner::remove_player(sim::CharacterId player) {
    next_turns_.erase(player);
    if (turn_ && turn_->player == player) {
        abandoned_.push_back(std::move(turn_->pending));
        lua_unref(machine_->get_state(), turn_->ref);
        turn_.reset();
    }
}

} // namespace game
