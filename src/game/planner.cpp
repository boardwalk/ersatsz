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
#include <string_view>
#include <utility>

namespace game {

namespace {

const logging::Tag kLog("game.planner");

// What each kind of thing the script is given is: a place in the world as
// where something is, a player, something placed, and a spot.
constexpr int kAtTag = 1;
constexpr int kPlayerTag = 2;
constexpr int kPlaceTag = 3;
constexpr int kSpotTag = 4;

// Nothing is looked for further off than this, in metres: it is to be
// walked to, and all the land within it is looked at.
constexpr double kFurthest = 4000.0;
// A turn that failed is tried again after this many seconds.
constexpr double kAfterFailing = 10.0;
constexpr double kLongestWait = 3600.0;

std::int32_t cells_of(double metres) {
    return static_cast<std::int32_t>(std::lround(std::clamp(metres, 0.0, kFurthest) *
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
    logging::info(kLog, "{}", line);
    return 0;
}

template <typename T> void push(lua_State* L, int tag, T value) {
    void* made = lua_newuserdatatagged(L, sizeof(T), tag);
    new (made) T(std::move(value));
    lua_getuserdatametatable(L, tag);
    lua_setmetatable(L, -2);
}

template <typename T> T& value_at(lua_State* L, int index, int tag, const char* what) {
    void* given = lua_touserdatatagged(L, index, tag);
    if (given == nullptr) {
        luaL_error(L, "this is given %s", what);
    }
    return *static_cast<T*>(given);
}

const world::Position& at_of(lua_State* L, int index) {
    return value_at<world::Position>(L, index, kAtTag, "where something is");
}

void push_at(lua_State* L, const world::Position& at) {
    push(L, kAtTag, at);
}

// The middle of a rectangle seen from above, at a height in cells.
world::Position middle_of(const world::Box& over, std::int32_t height) {
    return world::position_of(
        {over.low.x + (over.size.x / 2), height, over.low.z + (over.size.z / 2)});
}

// How far a place is from another seen from above, in metres.
double off(const world::Position& from, const world::Position& to) {
    const world::Vec3 way = world::from_to(from, to);
    return std::hypot(static_cast<double>(way.x), static_cast<double>(way.z));
}

// A square of the grid round a place, so many cells each way.
struct Square {
    world::Cell low;
    world::Cell high;
};
Square around(world::Cell middle, std::int32_t reach) {
    return {
        .low = {middle.x - reach, 0, middle.z - reach},
        .high = {middle.x + reach + 1, 0, middle.z + reach + 1},
    };
}

world::Position middle_of(const places::PlacedSite& site) {
    return middle_of(site.extent, site.placement.site.cutting.top);
}

bool inside(const world::Box& box, world::Cell at) {
    const world::Cell in = at - box.low;
    return in.x >= 0 && in.x < box.size.x && in.y >= 0 && in.y < box.size.y && in.z >= 0 &&
           in.z < box.size.z;
}

// require("@planner"): nothing, since it is there for its types alone, and
// there is nothing else to require.
int require(lua_State* L) {
    const char* path = luaL_checkstring(L, 1);
    if (std::string_view(path) != "@planner") {
        luaL_error(L, "require: there is no %s; the planner is given @planner", path);
    }
    lua_pushnil(L);
    return 1;
}

} // namespace

// Each finds the planner whose script is calling it.
struct Planner::Calls {
    static Planner& of(lua_State* L) {
        return *static_cast<Planner*>(lua_callbacks(L)->userdata);
    }

    static Player player_at(lua_State* L, int index) {
        const std::uint64_t number = value_at<std::uint64_t>(L, index, kPlayerTag, "a player");
        const std::optional<Player> player = of(L).given_.player(number);
        if (!player) {
            luaL_error(L, "the player has left");
        }
        return *player;
    }

    // player.NAME
    static int player_index(lua_State* L) {
        const std::string_view name = luaL_checkstring(L, 2);
        if (name == "been") {
            lua_pushcfunction(L, player_been, "been");
            return 1;
        }
        const Player player = player_at(L, 1);
        if (name == "at") {
            push_at(L, player.at);
        } else if (name == "flying") {
            lua_pushboolean(L, player.flying ? 1 : 0);
        } else if (name == "inside") {
            const world::Cell at = world::cell_of(player.at);
            const Square here = around(at, 0);
            const std::vector<const places::PlacedSite*> over =
                of(L).given_.places().over(here.low, here.high);
            const auto in = std::ranges::find_if(over, [&](const places::PlacedSite* site) {
                return inside(site->placement.site.envelope, at);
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

    // player:been(place)
    static int player_been(lua_State* L) {
        const Player player = player_at(L, 1);
        const std::uint32_t place = value_at<std::uint32_t>(L, 2, kPlaceTag, "a place");
        const std::vector<std::uint32_t>& been = player.kept->been;
        lua_pushboolean(L, std::ranges::find(been, place) != been.end() ? 1 : 0);
        return 1;
    }

    // place.NAME
    static int place_index(lua_State* L) {
        const std::uint32_t number = value_at<std::uint32_t>(L, 1, kPlaceTag, "a place");
        const std::string_view name = luaL_checkstring(L, 2);
        const places::PlacedSite* site = of(L).given_.places().find_kept(number);
        if (site == nullptr) {
            luaL_error(L, "place %u is there no longer", number);
        }
        if (name == "kind") {
            lua_pushstring(L, "dungeon");
        } else if (name == "number") {
            lua_pushnumber(L, number);
        } else if (name == "at") {
            push_at(L, middle_of(*site));
        } else if (name == "out") {
            push_at(L, world::position_of(site->placement.site.cutting.out));
        } else {
            luaL_error(L, "a place has no %s", lua_tostring(L, 2));
        }
        return 1;
    }

    // spot.NAME
    static int spot_index(lua_State* L) {
        const places::Spot& spot = value_at<std::shared_ptr<Held>>(L, 1, kSpotTag, "a spot")->spot;
        const std::string_view name = luaL_checkstring(L, 2);
        if (name == "kind") {
            lua_pushlstring(L, spot.kind->name.data(), spot.kind->name.size());
        } else if (name == "at") {
            push_at(L, middle_of(spot.room.over,
                                 world::floor_divide(spot.room.high, world::kStepsPerCell)));
        } else if (name == "noticed") {
            lua_pushnumber(L, static_cast<double>(spot.noticed));
        } else if (name == "seen") {
            lua_pushboolean(L, spot.seen ? 1 : 0);
        } else if (name == "faces") {
            lua_pushboolean(L, spot.faces ? 1 : 0);
        } else if (name == "uneven") {
            lua_pushnumber(L, static_cast<double>(spot.room.high - spot.room.low) /
                                  static_cast<double>(world::kStepsPerMetre));
        } else {
            luaL_error(L, "a spot has no %s", lua_tostring(L, 2));
        }
        return 1;
    }

    // world:near(at, metres)
    static int near(lua_State* L) {
        const world::Position at = at_of(L, 2);
        const double metres = std::clamp(luaL_checknumber(L, 3), 0.0, kFurthest);
        places::Places& places = of(L).given_.places();
        const Square about = around(world::cell_of(at), cells_of(metres));
        static_cast<void>(places.look(about.low, about.high));
        std::vector<std::pair<double, std::uint32_t>> found;
        for (const places::PlacedSite* site : places.over(about.low, about.high)) {
            if (const double away = off(at, middle_of(*site)); away <= metres) {
                found.emplace_back(away, site->number);
            }
        }
        std::ranges::sort(found);
        lua_createtable(L, static_cast<int>(found.size()), 0);
        for (std::size_t i = 0; i < found.size(); ++i) {
            push(L, kPlaceTag, found[i].second);
            lua_rawseti(L, -2, static_cast<int>(i) + 1);
        }
        return 1;
    }

    // world:find(kinds, from, nearest, furthest)
    static int find(lua_State* L) {
        Planner& planner = of(L);
        luaL_checktype(L, 2, LUA_TTABLE);
        std::vector<const places::Kind*> kinds;
        for (int i = 1; i <= lua_objlen(L, 2); ++i) {
            lua_rawgeti(L, 2, i);
            const char* name = luaL_checkstring(L, -1);
            const places::Kind* kind = places::kind_of(name);
            if (kind == nullptr) {
                luaL_error(L, "there is no kind of place called %s", name);
            }
            kinds.push_back(kind);
            lua_pop(L, 1);
        }
        const world::Cell from = world::cell_of(at_of(L, 3));
        const std::int32_t nearest = cells_of(luaL_checknumber(L, 4));
        const std::int32_t furthest = std::max(nearest, cells_of(luaL_checknumber(L, 5)));
        // What is as far again as the furthest has nothing to do with any
        // spot, whatever room either takes up.
        const Square about = around(from, 2 * furthest);
        places::Search search{
            .land = planner.given_.land(),
            .kinds = std::move(kinds),
            .from = from,
            .nearest = nearest,
            .furthest = furthest,
            .taken = planner.given_.places().extents(about.low, about.high),
            .remembered = planner.given_.remembered(from, furthest + places::kStandsOutWithin),
        };
        planner.taking_->waits =
            work::aside([search = std::move(search)] { return search.look(); });
        return lua_yield(L, 0);
    }

    // world:way(from, spot)
    static int way(lua_State* L) {
        Planner& planner = of(L);
        const world::Cell from = world::cell_of(at_of(L, 2));
        const std::shared_ptr<Held> to = value_at<std::shared_ptr<Held>>(L, 3, kSpotTag, "a spot");
        const world::Cell middle = world::cell_of(middle_of(to->spot.room.over, 0));
        const std::int32_t apart =
            std::max(std::abs(middle.x - from.x), std::abs(middle.z - from.z));
        const Square about = around(from, 2 * std::min(apart, cells_of(kFurthest)));
        planner.taking_->to = to;
        planner.taking_->waits =
            work::aside([land = planner.given_.land(), from, room = to->spot.room,
                         marks = planner.given_.places().marks(
                             about.low, about.high)]() -> std::optional<places::Site> {
                std::optional<places::Site> site = places::site_in(land, room);
                return site && places::way_to(land, from, *site, marks) ? site : std::nullopt;
            });
        return lua_yield(L, 0);
    }

    // world:place(spot)
    static int place(lua_State* L) {
        Planner& planner = of(L);
        Held& held = *value_at<std::shared_ptr<Held>>(L, 2, kSpotTag, "a spot");
        const std::optional<std::uint32_t> number = planner.put(held);
        if (number) {
            push(L, kPlaceTag, *number);
        } else {
            lua_pushnil(L);
        }
        return 1;
    }

    // A function of the world's that the script is given, its type as Luau
    // writes it, and what it does.
    struct Function {
        const char* name;
        lua_CFunction function;
        const char* type;
        std::string_view about;
    };
    static constexpr std::array<Function, 4> kFunctions = {
        Function{
            .name = "near",
            .function = near,
            .type = "(self: World, at: At, metres: number) -> { Place }",
            .about = "The places there are whose middles are that near, nearest first.",
        },
        Function{
            .name = "find",
            .function = find,
            .type = "(self: World, kinds: { string }, from: At, nearest: number, furthest: "
                    "number) -> { Spot }",
            .about = "The spots where one of any of those kinds could go, between so many\n"
                     "metres from somewhere and so many. This takes a while: the turn waits\n"
                     "for it, and the game does not.",
        },
        Function{
            .name = "way",
            .function = way,
            .type = "(self: World, from: At, spot: Spot) -> boolean",
            .about = "Whether what would go in a spot can be walked to. This takes a while,\n"
                     "as find does.",
        },
        Function{
            .name = "place",
            .function = place,
            .type = "(self: World, spot: Spot) -> Place?",
            .about = "Puts it there, and gives the place: or nil, if the ground will not do,\n"
                     "or something else has been put there since.",
        },
    };
};

std::string Planner::types() {
    std::string types = R"(--!strict
-- What the planner's script is given, for the type checker and for editors,
-- brought in with require("@planner"). Written by
-- `ersatsz-luaucheck --write` from src/game/planner.cpp: change it there.

-- Where something is in the world, which the script is given and hands on,
-- and cannot look into. There is no such field: it only keeps this from
-- being taken for anything else.
export type At = { read __at: true }

-- Something that has been placed.
export type Place = {
    read kind: string,
    read number: number,
    -- Its middle.
    read at: At,
    -- Where its way out leads.
    read out: At,
}

-- Somewhere that something could be placed, and what it would cost.
export type Spot = {
    -- What kind of place could go there.
    read kind: string,
    -- Its middle.
    read at: At,
    -- For how many seconds players had it in sight with nothing there;
    -- being in sight of it now is a hundred thousand.
    read noticed: number,
    -- Whether its top is in sight from where it was looked for.
    read seen: boolean,
    -- Whether the way into it is on that side.
    read faces: boolean,
    -- By how many metres the ground there rises and falls.
    read uneven: number,
}

-- The player whose turn it is, as they are now: they go on while a turn
-- waits.
export type Player = {
    -- Where they are.
    read at: At,
    -- Whether they fly, as only an admin may.
    read flying: boolean,
    -- The place whose dungeon they are in, if any.
    read inside: Place?,
    -- Whether they have gone into a place.
    read been: (self: Player, place: Place) -> boolean,
}

export type World = {
)";
    for (const Calls::Function& function : Calls::kFunctions) {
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

-- What the script gives back.
export type Planner = {
    -- A player's turn. It gives back how many seconds to leave them before
    -- their next, if more than one.
    step: (player: Player, world: World) -> number?,
}

return nil
)";
    return types;
}

Planner::Planner(Given& given, const std::filesystem::path& file)
    : given_(given), state_(luaL_newstate()) {
    open(file);
}

Planner::~Planner() {
    // The thread of a turn goes with the state it is a thread of.
    taking_.reset();
    lua_close(state_);
}

void Planner::report(const std::string& what) {
    if (reported_[what]++ == 0) {
        logging::error(kLog, "{}", what);
    }
}

// Puts what fits in a spot there, if there is still room.
std::optional<std::uint32_t> Planner::put(Held& held) {
    const world::Box& over = held.spot.room.over;
    const world::Cell clear(places::kApart, 0, places::kApart);
    if (!given_.places().extents(over.low - clear, over.low + over.size + clear).empty()) {
        return std::nullopt;
    }
    if (!held.site) {
        held.site = places::site_in(given_.land(), held.spot.room);
    }
    if (!held.site) {
        return std::nullopt;
    }
    std::uint32_t number = 0;
    try {
        number =
            given_.places().add({.site = *held.site, .seed = places::site_seed(*held.site)}).number;
    } catch (const std::exception& error) {
        logging::warn(kLog, "nothing could be made in a spot: {}", error.what());
        return std::nullopt;
    }
    logging::info(kLog, "{} {} placed, where it would be noticed for {:.0f} s",
                  held.spot.kind->name, number, held.spot.noticed);
    if (taking_) {
        taking_->placed += 1;
    }
    given_.placed(number);
    return number;
}

void Planner::open(const std::filesystem::path& file) {
    lua_State* L = state_;
    lua_callbacks(L)->userdata = this;
    luaL_openlibs(L);
    lua_pushcfunction(L, print, "print");
    lua_setglobal(L, "print");
    lua_pushcfunction(L, require, "require");
    lua_setglobal(L, "require");
    // A turn waits in the thread it is taken in, and in no other.
    for (const char* gone : {"os", "debug", "coroutine"}) {
        lua_pushnil(L);
        lua_setglobal(L, gone);
    }
    lua_setuserdatadtor(L, kSpotTag, [](lua_State* /*L*/, void* spot) {
        static_cast<std::shared_ptr<Held>*>(spot)->~shared_ptr();
    });
    const auto indexed = std::to_array<std::pair<int, lua_CFunction>>({
        {kPlayerTag, Calls::player_index},
        {kPlaceTag, Calls::place_index},
        {kSpotTag, Calls::spot_index},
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
    lua_createtable(L, 0, static_cast<int>(Calls::kFunctions.size()));
    for (const Calls::Function& function : Calls::kFunctions) {
        lua_pushcfunction(L, function.function, function.name);
        lua_setfield(L, -2, function.name);
    }
    lua_setreadonly(L, -1, 1);
    world_ = lua_ref(L, -1);
    lua_pop(L, 1);
    luaL_sandbox(L);

    const std::optional<std::string> read = files::read(file);
    if (!read) {
        report(file.string() + " cannot be read: nothing will be placed");
        return;
    }
    const std::string& source = *read;
    const std::string name = "=" + file.filename().string();
    std::size_t size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), nullptr, &size);
    const int loaded = luau_load(L, name.c_str(), bytecode, size, 0);
    std::free(bytecode); // NOLINT(*-no-malloc, *-owning-memory): Luau's to free so.
    if (loaded != 0 || lua_pcall(L, 0, 1, 0) != LUA_OK) {
        const char* said = lua_tostring(L, -1);
        report(said != nullptr ? said : file.string() + " could not be run");
        lua_settop(L, 0);
        return;
    }
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "step");
    }
    if (lua_isfunction(L, -1)) {
        step_ = lua_ref(L, -1);
    } else {
        report(file.string() + " gives back no table with a step function: nothing will be placed");
    }
    lua_settop(L, 0);
}

void Planner::begin(std::uint64_t player) {
    lua_State* thread = lua_newthread(state_);
    taking_ = std::make_unique<Taking>(Taking{
        .player = player,
        .thread = thread,
        .ref = lua_ref(state_, -1),
        .waits = {},
        .to = nullptr,
        .placed = 0,
    });
    lua_pop(state_, 1);
    lua_getref(thread, step_);
    push(thread, kPlayerTag, player);
    lua_getref(thread, world_);
    resume(2);
}

// The turn goes on with `given` things on its stack: for what it waited
// for, or to begin with. It ends, or comes to wait for something.
void Planner::resume(int given) {
    lua_State* thread = taking_->thread;
    const int status = lua_resume(thread, nullptr, given);
    if (status == LUA_YIELD) {
        return;
    }
    if (status != LUA_OK) {
        const char* said = lua_tostring(thread, -1);
        report(said != nullptr ? said : "failed, and did not say how");
        end(kAfterFailing);
        return;
    }
    end(lua_gettop(thread) > 0 && lua_isnumber(thread, -1) != 0 ? lua_tonumber(thread, -1) : 1.0);
}

void Planner::end(double wait) {
    lua_unref(state_, taking_->ref);
    due_[taking_->player] =
        ticks_ + static_cast<std::uint64_t>(std::clamp(wait, 1.0, kLongestWait) *
                                            static_cast<double>(sim::kTicksPerSecond));
    taking_->thread = nullptr;
}

bool Planner::ready() const {
    const auto done = [](const auto& waits) {
        if constexpr (requires { waits.ready(); }) {
            return waits.ready();
        } else {
            return true;
        }
    };
    return std::visit(done, taking_->waits);
}

// Gives the turn what it waited for, which it waits for here if that is
// not done yet.
void Planner::go_on() {
    lua_State* L = taking_->thread;
    auto waits = std::exchange(taking_->waits, std::monostate());
    if (auto* found = std::get_if<Spots>(&waits)) {
        const std::vector<places::Spot> spots = found->take();
        lua_createtable(L, static_cast<int>(spots.size()), 0);
        for (std::size_t i = 0; i < spots.size(); ++i) {
            push(L, kSpotTag, std::make_shared<Held>(Held{.spot = spots[i], .site = {}}));
            lua_rawseti(L, -2, static_cast<int>(i) + 1);
        }
    } else if (auto* way = std::get_if<Way>(&waits)) {
        const std::shared_ptr<Held> to = std::exchange(taking_->to, nullptr);
        std::optional<places::Site> site = way->take();
        lua_pushboolean(L, site ? 1 : 0);
        if (site) {
            to->site = std::move(site);
        }
    }
    resume(1);
}

void Planner::ticked() {
    ticks_ += 1;
    std::erase_if(abandoned_, [](const auto& waits) {
        const auto* spots = std::get_if<Spots>(&waits);
        const auto* way = std::get_if<Way>(&waits);
        return (spots == nullptr || spots->ready()) && (way == nullptr || way->ready());
    });
    if (step_ == 0) {
        return;
    }
    if (!taking_) {
        std::optional<std::pair<std::uint64_t, std::uint64_t>> next;
        for (const std::uint64_t player : given_.players()) {
            const std::pair due(due_[player], player);
            if (due.first <= ticks_ && (!next || due < *next)) {
                next = due;
            }
        }
        if (!next) {
            return;
        }
        begin(next->second);
    } else if (ready()) {
        go_on();
    }
    if (taking_ && taking_->thread == nullptr) {
        taking_.reset();
    }
}

int Planner::settle(std::uint64_t player) {
    int placed = 0;
    // Someone else's turn is let come to its end first.
    while (step_ != 0) {
        const bool theirs = !taking_ || taking_->player == player;
        if (!taking_) {
            begin(player);
        }
        while (taking_->thread != nullptr) {
            go_on();
        }
        const int now = std::exchange(taking_, nullptr)->placed;
        placed += theirs ? now : 0;
        if (theirs && now == 0) {
            break;
        }
    }
    return placed;
}

void Planner::left(std::uint64_t player) {
    due_.erase(player);
    if (taking_ && taking_->player == player) {
        abandoned_.push_back(std::move(taking_->waits));
        lua_unref(state_, taking_->ref);
        taking_.reset();
    }
}

} // namespace game
