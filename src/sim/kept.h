#pragma once

#include "record/fields.h"
#include "record/value.h"
#include "sim/sim.h"
#include "world/kept.h"

#include <cstdint>
#include <utility>

// What the things of the simulation are kept as, to send them: see
// record/fields.h. They are the same on every machine of one build, and
// are not for keeping from one build to the next.
namespace sim {

// What is asked of a character is a list of three numbers: east, south and
// the buttons.
[[nodiscard]] inline record::Value kept(const Input& input) {
    record::List list;
    list.items = {
        record::value_of(input.move_x),
        record::value_of(input.move_z),
        record::value_of(input.buttons),
    };
    return record::Value(std::move(list));
}

[[nodiscard]] inline bool kept_as(const record::Value& value, Input& input) {
    const auto* list = value.as<record::List>();
    return list != nullptr && list->items.size() == 3 &&
           record::read(list->items[0], input.move_x) &&
           record::read(list->items[1], input.move_z) &&
           record::read(list->items[2], input.buttons);
}

// What is asked of each character is a list of pairs: a character's id and
// what is asked of it, lowest id first.
[[nodiscard]] inline record::Value kept(const Inputs& inputs) {
    record::List list;
    for (const auto& [id, input] : inputs) {
        record::List pair;
        pair.items = {record::value_of(id), kept(input)};
        list.items.emplace_back(std::move(pair));
    }
    return record::Value(std::move(list));
}

[[nodiscard]] inline bool kept_as(const record::Value& value, Inputs& inputs) {
    const auto* list = value.as<record::List>();
    if (list == nullptr) {
        return false;
    }
    inputs.clear();
    for (const record::Value& each : list->items) {
        const auto* pair = each.as<record::List>();
        CharacterId id = 0;
        Input input;
        if (pair == nullptr || pair->items.size() != 2 || !record::read(pair->items[0], id) ||
            !kept_as(pair->items[1], input)) {
            return false;
        }
        inputs[id] = input;
    }
    return true;
}

template <typename Fields> void describe(Fields& fields, Rules& rules) {
    fields("characters_collide", rules.characters_collide);
}

template <typename Fields> void describe(Fields& fields, Controller& controller) {
    fields("modes", controller.modes);
    fields("buttons", controller.buttons);
    fields("late_jump", controller.late_jump);
    fields("early_jump", controller.early_jump);
    fields("jumping", controller.jumping);
    fields("grounded", controller.grounded);
    fields("falls", controller.falls);
    fields("portals", controller.portals);
    fields("facing", controller.facing);
    fields("safe", controller.safe);
    fields("keys", controller.keys);
}

// A character of a snapshot is a map of its fields, with the physics
// engine's state of it as bytes: it is not text.
[[nodiscard]] inline record::Value kept(const Snapshot::Character& character) {
    record::Map map;
    map.set("id", record::value_of(character.id));
    map.set("column", record::value_of(character.column));
    map.set("controller", record::value_of(character.controller));
    map.set("body", record::Value(record::Bytes{.bytes = character.body}));
    return record::Value(std::move(map));
}

[[nodiscard]] inline bool kept_as(const record::Value& value, Snapshot::Character& character) {
    const auto* map = value.as<record::Map>();
    if (map == nullptr) {
        return false;
    }
    const record::Value* id = map->find("id");
    const record::Value* column = map->find("column");
    const record::Value* controller = map->find("controller");
    const record::Value* body = map->find("body");
    const record::Bytes* bytes = body != nullptr ? body->as<record::Bytes>() : nullptr;
    if (id == nullptr || column == nullptr || controller == nullptr || bytes == nullptr ||
        !record::read(*id, character.id) || !record::read(*column, character.column) ||
        !record::read(*controller, character.controller)) {
        return false;
    }
    character.body = bytes->bytes;
    return true;
}

template <typename Fields> void describe(Fields& fields, Snapshot& snapshot) {
    fields("tick", snapshot.tick);
    fields("taken", snapshot.taken);
    fields("opened", snapshot.opened);
    fields("characters", snapshot.characters);
}

} // namespace sim
