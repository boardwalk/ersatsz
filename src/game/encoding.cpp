#include "game/encoding.h"

#include "script/scripts.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace game {

namespace {

record::Value encode_scripts(const script::Scripts& scripts) {
    record::Map map;
    for (const auto& [name, text] : scripts) {
        map.set(name, record::Value(text));
    }
    return record::Value(std::move(map));
}

// Returns null if they cannot be read.
script::SharedScripts decode_scripts(const record::Value* value) {
    const auto* texts = value != nullptr ? value->get_if<record::Map>() : nullptr;
    if (texts == nullptr) {
        return nullptr;
    }
    script::Scripts scripts;
    for (const auto& [name, text] : texts->get_fields()) {
        if (!record::read_value(text, scripts[name])) {
            return nullptr;
        }
    }
    return std::make_shared<const script::Scripts>(std::move(scripts));
}

} // namespace

record::Value encode(const WorldInfo& world) {
    record::Map map;
    map.set("recipe", record::make_value(world.recipe));
    map.set("scripts", encode_scripts(*world.scripts));
    map.set("scripts_version", record::make_value(world.scripts_version));
    map.set("ticks_per_second", record::make_value(world.ticks_per_second));
    return record::Value(std::move(map));
}

bool decode(const record::Value& value, WorldInfo& world) {
    const auto* map = value.get_if<record::Map>();
    const record::Value* recipe = map != nullptr ? map->find("recipe") : nullptr;
    const record::Value* version = map != nullptr ? map->find("scripts_version") : nullptr;
    const record::Value* rate = map != nullptr ? map->find("ticks_per_second") : nullptr;
    world.scripts = decode_scripts(map != nullptr ? map->find("scripts") : nullptr);
    return world.scripts != nullptr && recipe != nullptr && version != nullptr && rate != nullptr &&
           record::read_value(*recipe, world.recipe) &&
           record::read_value(*version, world.scripts_version) &&
           record::read_value(*rate, world.ticks_per_second);
}

record::Value encode(const ScriptsComing& coming) {
    record::Map map;
    map.set("version", record::make_value(coming.version));
    map.set("scripts", encode_scripts(*coming.scripts));
    return record::Value(std::move(map));
}

bool decode(const record::Value& value, ScriptsComing& coming) {
    const auto* map = value.get_if<record::Map>();
    const record::Value* version = map != nullptr ? map->find("version") : nullptr;
    coming.scripts = decode_scripts(map != nullptr ? map->find("scripts") : nullptr);
    return coming.scripts != nullptr && version != nullptr &&
           record::read_value(*version, coming.version);
}

record::Value encode(const AccountsInfo& accounts) {
    record::Map map;
    map.set("enabled", record::Value(accounts.enabled));
    map.set("realm", record::Value(account::convert_to_bytes(accounts.realm)));
    return record::Value(std::move(map));
}

bool decode(const record::Value& value, AccountsInfo& accounts) {
    const auto* map = value.get_if<record::Map>();
    const record::Value* enabled = map != nullptr ? map->find("enabled") : nullptr;
    const record::Value* realm = map != nullptr ? map->find("realm") : nullptr;
    const auto* bytes = realm != nullptr ? realm->get_if<record::Bytes>() : nullptr;
    const std::optional<account::Realm> read =
        bytes != nullptr ? account::read_realm(*bytes) : std::nullopt;
    if (enabled == nullptr || !read || !record::read_value(*enabled, accounts.enabled)) {
        return false;
    }
    accounts.realm = *read;
    return true;
}

record::Value encode(const Login& login) {
    record::Map map;
    map.set("seat", record::Value(std::uint64_t{login.seat}));
    map.set("name", record::Value(login.name));
    map.set("proof", record::Value(account::convert_to_bytes(login.proof)));
    return record::Value(std::move(map));
}

bool decode(const record::Value& value, Login& login) {
    const auto* map = value.get_if<record::Map>();
    const record::Value* seat = map != nullptr ? map->find("seat") : nullptr;
    const record::Value* name = map != nullptr ? map->find("name") : nullptr;
    const record::Value* proof = map != nullptr ? map->find("proof") : nullptr;
    const auto* bytes = proof != nullptr ? proof->get_if<record::Bytes>() : nullptr;
    const std::optional<account::Proof> read =
        bytes != nullptr ? account::read_proof(*bytes) : std::nullopt;
    if (seat == nullptr || name == nullptr || !read || !record::read_value(*seat, login.seat) ||
        !record::read_value(*name, login.name)) {
        return false;
    }
    login.proof = *read;
    return true;
}

record::Value encode(const Look& look) {
    record::List list;
    const auto put = [&](std::int64_t whole) { list.items.push_back(record::make_value(whole)); };
    for (const Spot* spot : {&look.eye, &look.aim}) {
        put(spot->sector.x);
        put(spot->sector.y);
        put(spot->sector.z);
        put(spot->x);
        put(spot->y);
        put(spot->z);
    }
    put(look.extra_fov);
    put((look.behind_portal ? 1 : 0) + (look.jumped ? 2 : 0) + (look.map_open ? 4 : 0));
    return record::Value(std::move(list));
}

bool decode(const record::Value& value, Look& look) {
    constexpr std::size_t kNumbers = 14;
    const auto* list = value.get_if<record::List>();
    if (list == nullptr || list->items.size() != kNumbers) {
        return false;
    }
    std::size_t at = 0;
    bool good = true;
    const auto take = [&](auto& whole) {
        good = record::read_value(list->items[at++], whole) && good;
    };
    for (Spot* spot : {&look.eye, &look.aim}) {
        take(spot->sector.x);
        take(spot->sector.y);
        take(spot->sector.z);
        take(spot->x);
        take(spot->y);
        take(spot->z);
    }
    take(look.extra_fov);
    std::uint8_t flags = 0;
    take(flags);
    look.behind_portal = (flags & 1U) != 0;
    look.jumped = (flags & 2U) != 0;
    look.map_open = (flags & 4U) != 0;
    return good;
}

} // namespace game
