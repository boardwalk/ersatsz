#include "game/encoding.h"

#include "script/scripts.h"

#include <cstddef>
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
    return record::Value(std::move(map));
}

bool decode(const record::Value& value, WorldInfo& world) {
    const auto* map = value.get_if<record::Map>();
    const record::Value* recipe = map != nullptr ? map->find("recipe") : nullptr;
    const record::Value* version = map != nullptr ? map->find("scripts_version") : nullptr;
    world.scripts = decode_scripts(map != nullptr ? map->find("scripts") : nullptr);
    return world.scripts != nullptr && recipe != nullptr && version != nullptr &&
           record::read_value(*recipe, world.recipe) &&
           record::read_value(*version, world.scripts_version);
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

} // namespace game
