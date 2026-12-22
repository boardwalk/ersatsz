#include "game/kept.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace game {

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
    put((look.behind ? 1 : 0) + (look.jumped ? 2 : 0) + (look.mapped ? 4 : 0));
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
    look.mapped = (flags & 4U) != 0;
    return good;
}

} // namespace game
