#include "host/wire.h"

#include "host/kept.h"
#include "host/level.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "sim/kept.h"
#include "world/kept.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <utility>
#include <variant>

namespace host {

namespace {

// A thing with its name before it: how one of several kinds of thing is
// told from the others.
template <typename T> record::Value named(const char* name, const T& thing) {
    record::List list;
    list.items = {record::Value(name), record::value_of(thing)};
    return record::Value(std::move(list));
}

// The name before a thing and what follows it, if that is what a value
// is.
struct Named {
    std::string_view name;
    const record::Value* thing = nullptr;
};

std::optional<Named> named_in(const record::Value& value) {
    const auto* list = value.as<record::List>();
    const auto* name =
        list != nullptr && list->items.size() == 2 ? list->items[0].as<std::string>() : nullptr;
    if (name == nullptr) {
        return std::nullopt;
    }
    return Named{.name = *name, .thing = &list->items[1]};
}

// Reads a thing of one kind into something that may be of several.
template <typename T, typename Any> bool read_into(const record::Value& value, Any& any) {
    T thing;
    if (!record::read(value, thing)) {
        return false;
    }
    any = std::move(thing);
    return true;
}

constexpr const char* name_of(const Added* /*unused*/) {
    return "added";
}
constexpr const char* name_of(const Removed* /*unused*/) {
    return "removed";
}
constexpr const char* name_of(const Carried* /*unused*/) {
    return "carried";
}
constexpr const char* name_of(const Moded* /*unused*/) {
    return "moded";
}
constexpr const char* name_of(const Sited* /*unused*/) {
    return "sited";
}

constexpr const char* name_of(const List* /*unused*/) {
    return "list";
}
constexpr const char* name_of(const Join* /*unused*/) {
    return "join";
}
constexpr const char* name_of(const Leave* /*unused*/) {
    return "leave";
}
constexpr const char* name_of(const Input* /*unused*/) {
    return "input";
}
constexpr const char* name_of(const Mode* /*unused*/) {
    return "mode";
}
constexpr const char* name_of(const Looked* /*unused*/) {
    return "looked";
}
constexpr const char* name_of(const Place* /*unused*/) {
    return "place";
}
constexpr const char* name_of(const Follow* /*unused*/) {
    return "follow";
}
constexpr const char* name_of(const Reached* /*unused*/) {
    return "reached";
}

constexpr const char* name_of(const Characters* /*unused*/) {
    return "characters";
}
constexpr const char* name_of(const Welcome* /*unused*/) {
    return "welcome";
}
constexpr const char* name_of(const Refused* /*unused*/) {
    return "refused";
}
constexpr const char* name_of(const Left* /*unused*/) {
    return "left";
}
constexpr const char* name_of(const Going* /*unused*/) {
    return "going";
}
constexpr const char* name_of(const Began* /*unused*/) {
    return "began";
}
constexpr const char* name_of(const Ticked* /*unused*/) {
    return "ticked";
}
constexpr const char* name_of(const Dropped* /*unused*/) {
    return "dropped";
}
constexpr const char* name_of(const Accounts* /*unused*/) {
    return "accounts";
}
constexpr const char* name_of(const LoggedIn* /*unused*/) {
    return "logged_in";
}
constexpr const char* name_of(const Denied* /*unused*/) {
    return "denied";
}
constexpr const char* name_of(const Login* /*unused*/) {
    return "login";
}

// The name of a kind of thing.
template <typename T> constexpr const char* name() {
    return name_of(static_cast<const T*>(nullptr));
}

constexpr const char* kWorld = "world";
constexpr const char* kPlaced = "placed";

// One of the kinds of thing that something may be: its name, and what
// reads it.
template <typename Any> struct Kind {
    std::string_view name;
    bool (*read)(const record::Value&, Any&);
};

template <typename T, typename Any> constexpr Kind<Any> kind() {
    return {.name = name<T>(), .read = &read_into<T, Any>};
}

// What a client asks; and what it is told, but for the level and the
// sites, which are made again as they are read.
constexpr std::array<Kind<Asked>, 10> kAsked = {
    kind<List, Asked>(),  kind<Join, Asked>(),   kind<Leave, Asked>(),  kind<Input, Asked>(),
    kind<Mode, Asked>(),  kind<Place, Asked>(),  kind<Follow, Asked>(), kind<Reached, Asked>(),
    kind<Login, Asked>(), kind<Looked, Asked>(),
};
constexpr std::array<Kind<Told>, 11> kTold = {
    kind<Characters, Told>(), kind<Welcome, Told>(), kind<Refused, Told>(), kind<Going, Told>(),
    kind<Began, Told>(),      kind<Ticked, Told>(),  kind<Dropped, Told>(), kind<Accounts, Told>(),
    kind<LoggedIn, Told>(),   kind<Denied, Told>(),  kind<Left, Told>(),
};

// Reads a named thing as whichever of some kinds has its name: nothing if
// none has, or it is not what that kind holds.
template <typename Any, std::size_t Count>
std::optional<Any> read_named(const Named& named, const std::array<Kind<Any>, Count>& kinds) {
    for (const Kind<Any>& each : kinds) {
        if (each.name == named.name) {
            Any any;
            return each.read(*named.thing, any) ? std::optional<Any>(std::move(any)) : std::nullopt;
        }
    }
    return std::nullopt;
}

} // namespace

record::Value kept(const Accounts& accounts) {
    record::Map map;
    map.set("kept", record::Value(accounts.kept));
    map.set("realm", record::Value(account::bytes_of(accounts.realm)));
    return record::Value(std::move(map));
}

bool kept_as(const record::Value& value, Accounts& accounts) {
    const auto* map = value.as<record::Map>();
    const record::Value* kept = map != nullptr ? map->find("kept") : nullptr;
    const record::Value* realm = map != nullptr ? map->find("realm") : nullptr;
    const auto* bytes = realm != nullptr ? realm->as<record::Bytes>() : nullptr;
    const std::optional<account::Realm> read =
        bytes != nullptr ? account::realm_of(*bytes) : std::nullopt;
    if (kept == nullptr || !read || !record::read(*kept, accounts.kept)) {
        return false;
    }
    accounts.realm = *read;
    return true;
}

record::Value kept(const Login& login) {
    record::Map map;
    map.set("seat", record::Value(std::uint64_t{login.seat}));
    map.set("name", record::Value(login.name));
    map.set("proof", record::Value(account::bytes_of(login.proof)));
    return record::Value(std::move(map));
}

bool kept_as(const record::Value& value, Login& login) {
    const auto* map = value.as<record::Map>();
    const record::Value* seat = map != nullptr ? map->find("seat") : nullptr;
    const record::Value* name = map != nullptr ? map->find("name") : nullptr;
    const record::Value* proof = map != nullptr ? map->find("proof") : nullptr;
    const auto* bytes = proof != nullptr ? proof->as<record::Bytes>() : nullptr;
    const std::optional<account::Proof> read =
        bytes != nullptr ? account::proof_from(*bytes) : std::nullopt;
    if (seat == nullptr || name == nullptr || !read || !record::read(*seat, login.seat) ||
        !record::read(*name, login.name)) {
        return false;
    }
    login.proof = *read;
    return true;
}

record::Value kept(const Look& look) {
    record::List list;
    const auto put = [&](std::int64_t whole) { list.items.push_back(record::value_of(whole)); };
    for (const Spot* spot : {&look.eye, &look.aim}) {
        put(spot->sector.x);
        put(spot->sector.y);
        put(spot->sector.z);
        put(spot->x);
        put(spot->y);
        put(spot->z);
    }
    put(look.wider);
    put((look.behind ? 1 : 0) + (look.jumped ? 2 : 0));
    return record::Value(std::move(list));
}

bool kept_as(const record::Value& value, Look& look) {
    constexpr std::size_t kNumbers = 14;
    const auto* list = value.as<record::List>();
    if (list == nullptr || list->items.size() != kNumbers) {
        return false;
    }
    std::size_t at = 0;
    bool good = true;
    const auto take = [&](auto& whole) { good = record::read(list->items[at++], whole) && good; };
    for (Spot* spot : {&look.eye, &look.aim}) {
        take(spot->sector.x);
        take(spot->sector.y);
        take(spot->sector.z);
        take(spot->x);
        take(spot->y);
        take(spot->z);
    }
    take(look.wider);
    std::uint8_t flags = 0;
    take(flags);
    look.behind = (flags & 1U) != 0;
    look.jumped = (flags & 2U) != 0;
    return good;
}

record::Value kept(const Looking& looking) {
    record::List list;
    list.items.push_back(record::value_of(looking.character));
    list.items.push_back(kept(looking.look));
    return record::Value(std::move(list));
}

bool kept_as(const record::Value& value, Looking& looking) {
    const auto* list = value.as<record::List>();
    return list != nullptr && list->items.size() == 2 &&
           record::read(list->items[0], looking.character) && kept_as(list->items[1], looking.look);
}

record::Value kept(const Change& change) {
    return std::visit([](const auto& each) { return named(name_of(&each), each); }, change);
}

bool kept_as(const record::Value& value, Change& change) {
    const std::optional<Named> named = named_in(value);
    if (!named) {
        return false;
    }
    if (named->name == name<Added>()) {
        return read_into<Added>(*named->thing, change);
    }
    if (named->name == name<Removed>()) {
        return read_into<Removed>(*named->thing, change);
    }
    if (named->name == name<Carried>()) {
        return read_into<Carried>(*named->thing, change);
    }
    if (named->name == name<Moded>()) {
        return read_into<Moded>(*named->thing, change);
    }
    return named->name == name<Sited>() && read_into<Sited>(*named->thing, change);
}

std::string wire_of(const Asked& asked) {
    return record::cbor_of(
        std::visit([](const auto& each) { return named(name_of(&each), each); }, asked));
}

std::optional<Asked> asked_of(std::string_view wire) {
    const std::optional<record::Value> value = record::value_of_cbor(wire);
    const std::optional<Named> named = value ? named_in(*value) : std::nullopt;
    return named ? read_named(*named, kAsked) : std::nullopt;
}

std::string wire_of(const Told& told) {
    if (const auto* world = std::get_if<World>(&told)) {
        // Nothing that makes a level makes one from no recipe.
        return world->made_from.kind.empty() ? std::string()
                                             : record::cbor_of(named(kWorld, world->made_from));
    }
    if (const auto* placed = std::get_if<Placed>(&told)) {
        return record::cbor_of(named(kPlaced, placed->site.placement));
    }
    return record::cbor_of(std::visit(
        [](const auto& each) {
            using Kind = std::decay_t<decltype(each)>;
            if constexpr (std::same_as<Kind, World> || std::same_as<Kind, Placed>) {
                return record::Value();
            } else {
                return named(name_of(&each), each);
            }
        },
        told));
}

Reading::Reading(std::string map_path) : map_path_(std::move(map_path)) {}

std::optional<Told> Reading::told(std::string_view wire) {
    const std::optional<record::Value> value = record::value_of_cbor(wire);
    const std::optional<Named> named = value ? named_in(*value) : std::nullopt;
    if (!named) {
        return std::nullopt;
    }
    const std::string_view name = named->name;
    const record::Value& thing = *named->thing;
    if (name == kWorld) {
        Recipe recipe;
        std::optional<Level> made =
            record::read(thing, recipe) ? make_level(recipe, map_path_) : std::nullopt;
        if (!made) {
            return std::nullopt;
        }
        map_ = std::move(made->map);
        return World{.made_from = std::move(recipe), .level = std::move(made->level)};
    }
    if (name == kPlaced) {
        world::Placement placement;
        if (!record::read(thing, placement)) {
            return std::nullopt;
        }
        try {
            return Placed{.site = places_.add(placement)};
        } catch (const std::exception&) {
            // Its dungeon cannot be made in it: not a site this build places.
            return std::nullopt;
        }
    }
    return read_named(*named, kTold);
}

} // namespace host
