#include "game/planner.h"

#include "files/files.h"
#include "logging/logging.h"
#include "lua.h"
#include "luacode.h"
#include "lualib.h"
#include "sim/sim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <new>
#include <ranges>
#include <string_view>
#include <utility>

namespace game {

namespace {

const logging::Tag kLog("game.planner");

// The tags of the userdata types passed to the script.
constexpr int kAtTag = 1;
constexpr int kPlayerTag = 2;
constexpr int kPlaceTag = 3;
constexpr int kSpotTag = 4;

// In metres. Players walk there, and all the land within it is searched.
constexpr double kMaxSearchDistance = 4000.0;
constexpr double kRetrySeconds = 10.0;
constexpr double kMaxWaitSeconds = 3600.0;

std::int32_t convert_to_cells(double metres) {
    return static_cast<std::int32_t>(std::lround(std::clamp(metres, 0.0, kMaxSearchDistance) *
                                                 static_cast<double>(world::kCellsPerMetre)));
}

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
    return get_value<world::Position>(L, index, kAtTag, "a position");
}

void push_position(lua_State* L, const world::Position& at) {
    push(L, kAtTag, at);
}

// `height` is in cells.
world::Position get_middle(const world::Box& over, std::int32_t height) {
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

world::Position get_middle(const places::PlacedSite& site) {
    return get_middle(site.area, site.placement.site.cutting.ramp_top);
}

bool is_inside(const world::Box& box, world::Cell at) {
    const world::Cell in = at - box.low;
    return in.x >= 0 && in.x < box.size.x && in.y >= 0 && in.y < box.size.y && in.z >= 0 &&
           in.z < box.size.z;
}

// Scripts require "@planner" only for its types, so this returns nil.
int require(lua_State* L) {
    const char* path = luaL_checkstring(L, 1);
    if (std::string_view(path) != "@planner") {
        luaL_error(L, "require: %s does not exist; the planner can use @planner", path);
    }
    lua_pushnil(L);
    return 1;
}

} // namespace

// The functions the script can call.
struct Planner::ScriptApi {
    static Planner& get_planner(lua_State* L) {
        return *static_cast<Planner*>(lua_callbacks(L)->userdata);
    }

    static Player get_player(lua_State* L, int index) {
        const std::uint64_t number = get_value<std::uint64_t>(L, index, kPlayerTag, "a player");
        const std::optional<Player> player = get_planner(L).access_.find_player(number);
        if (!player) {
            luaL_error(L, "the player has left");
        }
        return *player;
    }

    static int get_player_field(lua_State* L) {
        const std::string_view name = luaL_checkstring(L, 2);
        if (name == "has_entered") {
            lua_pushcfunction(L, check_has_entered, "has_entered");
            return 1;
        }
        const Player player = get_player(L, 1);
        if (name == "at") {
            push_position(L, player.at);
        } else if (name == "flying") {
            lua_pushboolean(L, player.flying ? 1 : 0);
        } else if (name == "inside") {
            const world::Cell at = world::get_cell(player.at);
            const Square here = make_square(at, 0);
            const std::vector<const places::PlacedSite*> over =
                get_planner(L).access_.get_placed_sites().find_in_area(here.low, here.high);
            const auto in = std::ranges::find_if(over, [&](const places::PlacedSite* site) {
                return is_inside(site->placement.site.envelope, at);
            });
            if (in == over.end()) {
                lua_pushnil(L);
            } else {
                push(L, kPlaceTag, (*in)->number);
            }
        } else {
            luaL_error(L, "a player has no %s", lua_tostring(L, 2));
        }
        return 1;
    }

    static int check_has_entered(lua_State* L) {
        const Player player = get_player(L, 1);
        const std::uint32_t place = get_value<std::uint32_t>(L, 2, kPlaceTag, "a place");
        const std::vector<std::uint32_t>& been = player.saved->sites_entered;
        lua_pushboolean(L, std::ranges::find(been, place) != been.end() ? 1 : 0);
        return 1;
    }

    static int get_place_field(lua_State* L) {
        const std::uint32_t number = get_value<std::uint32_t>(L, 1, kPlaceTag, "a place");
        const std::string_view name = luaL_checkstring(L, 2);
        const places::PlacedSite* site =
            get_planner(L).access_.get_placed_sites().find_or_load(number);
        if (site == nullptr) {
            luaL_error(L, "place %u does not exist any more", number);
        }
        if (name == "kind") {
            lua_pushstring(L, "dungeon");
        } else if (name == "number") {
            lua_pushnumber(L, number);
        } else if (name == "at") {
            push_position(L, get_middle(*site));
        } else if (name == "out") {
            push_position(L, world::make_position(site->placement.site.cutting.exit));
        } else {
            luaL_error(L, "a place has no %s", lua_tostring(L, 2));
        }
        return 1;
    }

    static int get_spot_field(lua_State* L) {
        const places::Spot& spot =
            get_value<std::shared_ptr<SpotState>>(L, 1, kSpotTag, "a spot")->spot;
        const std::string_view name = luaL_checkstring(L, 2);
        if (name == "kind") {
            lua_pushlstring(L, spot.kind->name.data(), spot.kind->name.size());
        } else if (name == "at") {
            push_position(L, get_middle(spot.room.area, world::divide_down(spot.room.highest,
                                                                           world::kStepsPerCell)));
        } else if (name == "noticed") {
            lua_pushnumber(L, static_cast<double>(spot.noticed_seconds));
        } else if (name == "seen") {
            lua_pushboolean(L, spot.is_in_sight ? 1 : 0);
        } else if (name == "faces") {
            lua_pushboolean(L, spot.is_facing ? 1 : 0);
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
        places::PlacedSites& places = get_planner(L).access_.get_placed_sites();
        const Square area = make_square(world::get_cell(at), convert_to_cells(metres));
        static_cast<void>(places.load_area(area.low, area.high));
        std::vector<std::pair<double, std::uint32_t>> found;
        for (const places::PlacedSite* site : places.find_in_area(area.low, area.high)) {
            if (const double distance = get_distance(at, get_middle(*site)); distance <= metres) {
                found.emplace_back(distance, site->number);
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
        luaL_checktype(L, 2, LUA_TTABLE);
        std::vector<const places::SiteKind*> kinds;
        for (int i = 1; i <= lua_objlen(L, 2); ++i) {
            lua_rawgeti(L, 2, i);
            const char* name = luaL_checkstring(L, -1);
            const places::SiteKind* kind = places::find_kind(name);
            if (kind == nullptr) {
                luaL_error(L, "unknown kind of place: %s", name);
            }
            kinds.push_back(kind);
            lua_pop(L, 1);
        }
        const world::Cell from = world::get_cell(get_position_at(L, 3));
        const std::int32_t nearest = convert_to_cells(luaL_checknumber(L, 4));
        const std::int32_t furthest = std::max(nearest, convert_to_cells(luaL_checknumber(L, 5)));
        // Anything further away cannot get in the way.
        const Square area = make_square(from, 2 * furthest);
        places::SpotSearch search{
            .land = planner.access_.get_land(),
            .kinds = std::move(kinds),
            .from = from,
            .min_distance = nearest,
            .max_distance = furthest,
            .occupied = planner.access_.get_placed_sites().get_areas(area.low, area.high),
            .viewpoints =
                planner.access_.find_remembered(from, furthest + places::kMaxNoticeDistance),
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
        const world::Cell middle = world::get_cell(get_middle(spot->spot.room.area, 0));
        const std::int32_t distance =
            std::max(std::abs(middle.x - from.x), std::abs(middle.z - from.z));
        const Square area =
            make_square(from, 2 * std::min(distance, convert_to_cells(kMaxSearchDistance)));
        planner.turn_->way_target = spot;
        planner.turn_->pending =
            work::start_task([land = planner.access_.get_land(), from, room = spot->spot.room,
                              obstacles = planner.access_.get_placed_sites().get_obstacles(
                                  area.low, area.high)] -> std::optional<places::Site> {
                std::optional<places::Site> site = places::make_site(land, room);
                return site && places::find_way_to_site(land, from, *site, obstacles)
                           ? site
                           : std::nullopt;
            });
        return lua_yield(L, 0);
    }

    static int fill_spot(lua_State* L) {
        Planner& planner = get_planner(L);
        SpotState& held = *get_value<std::shared_ptr<SpotState>>(L, 2, kSpotTag, "a spot");
        const std::optional<std::uint32_t> number = planner.fill_spot(held);
        if (number) {
            push(L, kPlaceTag, *number);
        } else {
            lua_pushnil(L);
        }
        return 1;
    }

    // `type` and `about` go into the generated type file.
    struct Function {
        const char* name;
        lua_CFunction function;
        const char* type;
        std::string_view about;
    };
    static constexpr std::array<Function, 4> kFunctions = {
        Function{
            .name = "find_near",
            .function = find_near,
            .type = "(self: World, at: At, metres: number) -> { Place }",
            .about = "Returns the places within a distance, nearest first.",
        },
        Function{
            .name = "find",
            .function = find_spots,
            .type = "(self: World, kinds: { string }, from: At, nearest: number, furthest: "
                    "number) -> { Spot }",
            .about = "Returns the spots where one of the kinds could go, between two distances\n"
                     "in metres. This is slow: the turn waits for it, but the game goes on.",
        },
        Function{
            .name = "can_walk",
            .function = find_way,
            .type = "(self: World, from: At, spot: Spot) -> boolean",
            .about = "Returns true if the player could walk to the spot. Slow, like find.",
        },
        Function{
            .name = "place",
            .function = fill_spot,
            .type = "(self: World, spot: Spot) -> Place?",
            .about = "Places the spot's kind there. Returns nil if the ground is unsuitable or\n"
                     "something else has been placed there since.",
        },
    };
};

std::string Planner::get_script_types() {
    std::string types = R"(--!strict
-- The types that the planner's script uses, from require("@planner").
-- `ersatsz-luaucheck --write` generates this file from src/game/planner.cpp,
-- so make changes there.

-- A position in the world. Scripts can pass it on but not look inside: the
-- field does not exist, and only keeps other tables from being accepted.
export type At = { read __at: true }

-- A place that is in the world.
export type Place = {
    read kind: string,
    read number: number,
    -- The middle of the place.
    read at: At,
    -- The position that its exit leads to.
    read out: At,
}

-- Ground where a place could go.
export type Spot = {
    -- The kind of place that fits here.
    read kind: string,
    -- The middle of the spot.
    read at: At,
    -- How many seconds players have seen this ground empty, or 100,000 if
    -- one can see it now.
    read noticed: number,
    -- True if its top can be seen from the position searched from.
    read seen: boolean,
    -- True if its entrance faces that position.
    read faces: boolean,
    -- The difference in metres between its highest and lowest ground.
    read uneven: number,
}

-- The player whose turn it is. Fields give their current values, which can
-- change while a turn waits.
export type Player = {
    read at: At,
    -- Only admins can fly.
    read flying: boolean,
    -- The place that the player is inside, if any.
    read inside: Place?,
    -- Returns true if the player has ever entered the place.
    read has_entered: (self: Player, place: Place) -> boolean,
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
}

return nil
)";
    return types;
}

Planner::Planner(WorldAccess& access, const std::filesystem::path& file)
    : access_(access), state_(luaL_newstate()) {
    load_script(file);
}

Planner::~Planner() {
    turn_.reset();
    lua_close(state_);
}

void Planner::report_once(const std::string& what) {
    if (reported_[what]++ == 0) {
        logging::log_error(kLog, "{}", what);
    }
}

std::optional<std::uint32_t> Planner::fill_spot(SpotState& held) {
    const world::Box& area = held.spot.room.area;
    const world::Cell margin(places::kMinGap, 0, places::kMinGap);
    if (!access_.get_placed_sites()
             .get_areas(area.low - margin, area.low + area.size + margin)
             .empty()) {
        return std::nullopt;
    }
    if (!held.site) {
        held.site = places::make_site(access_.get_land(), held.spot.room);
    }
    if (!held.site) {
        return std::nullopt;
    }
    std::uint32_t number = 0;
    try {
        number = access_.get_placed_sites()
                     .add({.site = *held.site, .seed = places::make_site_seed(*held.site)})
                     .number;
    } catch (const std::exception& error) {
        logging::log_warning(kLog, "could not make a dungeon in a spot: {}", error.what());
        return std::nullopt;
    }
    logging::log_info(kLog, "placed {} {}, on ground that was in view for {:.0f} s",
                      held.spot.kind->name, number, held.spot.noticed_seconds);
    if (turn_) {
        turn_->placed_count += 1;
    }
    access_.handle_placed(number);
    return number;
}

void Planner::load_script(const std::filesystem::path& file) {
    lua_State* L = state_;
    lua_callbacks(L)->userdata = this;
    luaL_openlibs(L);
    lua_pushcfunction(L, print, "print");
    lua_setglobal(L, "print");
    lua_pushcfunction(L, require, "require");
    lua_setglobal(L, "require");
    // Scripts may not start coroutines, because turns wait by yielding.
    for (const char* library : {"os", "debug", "coroutine"}) {
        lua_pushnil(L);
        lua_setglobal(L, library);
    }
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
    lua_setuserdatametatable(L, kAtTag);
    lua_createtable(L, 0, static_cast<int>(ScriptApi::kFunctions.size()));
    for (const ScriptApi::Function& function : ScriptApi::kFunctions) {
        lua_pushcfunction(L, function.function, function.name);
        lua_setfield(L, -2, function.name);
    }
    lua_setreadonly(L, -1, 1);
    world_ref_ = lua_ref(L, -1);
    lua_pop(L, 1);
    luaL_sandbox(L);

    const std::optional<std::string> source_text = files::read(file);
    if (!source_text) {
        report_once(file.string() + " could not be read, so nothing will be placed");
        return;
    }
    const std::string& source = *source_text;
    const std::string name = "=" + file.filename().string();
    std::size_t size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), nullptr, &size);
    const int loaded = luau_load(L, name.c_str(), bytecode, size, 0);
    std::free(bytecode); // NOLINT(*-no-malloc, *-owning-memory): Luau's to free so.
    if (loaded != 0 || lua_pcall(L, 0, 1, 0) != LUA_OK) {
        const char* message = lua_tostring(L, -1);
        report_once(message != nullptr ? message : file.string() + " could not be run");
        lua_settop(L, 0);
        return;
    }
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "step");
    }
    if (lua_isfunction(L, -1)) {
        step_ref_ = lua_ref(L, -1);
    } else {
        report_once(file.string() +
                    " does not return a table with a step function, so nothing will be placed");
    }
    lua_settop(L, 0);
}

void Planner::start_turn(std::uint64_t player) {
    lua_State* thread = lua_newthread(state_);
    turn_ = std::make_unique<Turn>(Turn{
        .player = player,
        .thread = thread,
        .ref = lua_ref(state_, -1),
        .pending = {},
        .way_target = nullptr,
        .placed_count = 0,
    });
    lua_pop(state_, 1);
    lua_getref(thread, step_ref_);
    push(thread, kPlayerTag, player);
    lua_getref(thread, world_ref_);
    resume(2);
}

// Runs the script until it finishes or waits. `values` is how many it has on
// its stack.
void Planner::resume(int values) {
    lua_State* thread = turn_->thread;
    const int status = lua_resume(thread, nullptr, values);
    if (status == LUA_YIELD) {
        return;
    }
    if (status != LUA_OK) {
        const char* message = lua_tostring(thread, -1);
        report_once(message != nullptr ? message : "the script failed without a message");
        end_turn(kRetrySeconds);
        return;
    }
    end_turn(lua_gettop(thread) > 0 && lua_isnumber(thread, -1) != 0 ? lua_tonumber(thread, -1)
                                                                     : 1.0);
}

void Planner::end_turn(double wait) {
    lua_unref(state_, turn_->ref);
    next_turns_[turn_->player] =
        ticks_ + static_cast<std::uint64_t>(std::clamp(wait, 1.0, kMaxWaitSeconds) *
                                            static_cast<double>(sim::kTicksPerSecond));
    turn_->thread = nullptr;
}

bool Planner::is_ready() const {
    const auto done = [](const auto& waits) {
        if constexpr (requires { waits.ready(); }) {
            return waits.ready();
        } else {
            return true;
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
            push(L, kSpotTag, std::make_shared<SpotState>(SpotState{.spot = spot, .site = {}}));
            lua_rawseti(L, -2, static_cast<int>(index) + 1);
        }
    } else if (auto* way = std::get_if<Way>(&waits)) {
        const std::shared_ptr<SpotState> to = std::exchange(turn_->way_target, nullptr);
        std::optional<places::Site> site = way->take();
        lua_pushboolean(L, site ? 1 : 0);
        if (site) {
            to->site = std::move(site);
        }
    }
    resume(1);
}

void Planner::run_tick() {
    ticks_ += 1;
    std::erase_if(abandoned_, [](const auto& waits) {
        const auto* spots = std::get_if<Spots>(&waits);
        const auto* way = std::get_if<Way>(&waits);
        return (spots == nullptr || spots->is_ready()) && (way == nullptr || way->is_ready());
    });
    if (step_ref_ == 0) {
        return;
    }
    if (!turn_) {
        std::optional<std::pair<std::uint64_t, std::uint64_t>> next;
        for (const std::uint64_t player : access_.get_players()) {
            const std::pair due(next_turns_[player], player);
            if (due.first <= ticks_ && (!next || due < *next)) {
                next = due;
            }
        }
        if (!next) {
            return;
        }
        start_turn(next->second);
    } else if (is_ready()) {
        continue_turn();
    }
    if (turn_ && turn_->thread == nullptr) {
        turn_.reset();
    }
}

int Planner::run_turns_for(std::uint64_t player) {
    int placed = 0;
    // Let another player's turn finish first.
    while (step_ref_ != 0) {
        const bool is_own_turn = !turn_ || turn_->player == player;
        if (!turn_) {
            start_turn(player);
        }
        while (turn_->thread != nullptr) {
            continue_turn();
        }
        const int placed_now = std::exchange(turn_, nullptr)->placed_count;
        placed += is_own_turn ? placed_now : 0;
        if (is_own_turn && placed_now == 0) {
            break;
        }
    }
    return placed;
}

void Planner::remove_player(std::uint64_t player) {
    next_turns_.erase(player);
    if (turn_ && turn_->player == player) {
        abandoned_.push_back(std::move(turn_->pending));
        lua_unref(state_, turn_->ref);
        turn_.reset();
    }
}

} // namespace game
