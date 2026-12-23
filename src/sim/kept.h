#pragma once

#include "record/fields.h"
#include "record/value.h"
#include "sim/sim.h"
#include "world/kept.h"

#include <concepts>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

// What the objects of the simulation are kept as, to send them: see
// record/fields.h. They are the same on every machine of one build, and
// are not for keeping from one build to the next.
namespace sim {

// What is asked of a character is a list of three numbers: east, south and
// the buttons; and of one that uses something or puts something down three
// more: what is used, with what, and what is put down, any of which may be
// nought.
[[nodiscard]] inline record::Value encode(const Input& input) {
    record::List list;
    list.items = {
        record::value_of(input.move_x),
        record::value_of(input.move_z),
        record::value_of(input.buttons),
    };
    if (input.use != 0 || input.drop != 0) {
        list.items.push_back(record::value_of(input.use));
        list.items.push_back(record::value_of(input.with));
        list.items.push_back(record::value_of(input.drop));
    }
    return record::Value(std::move(list));
}

[[nodiscard]] inline bool decode(const record::Value& value, Input& input) {
    const auto* list = value.as<record::List>();
    input.use = 0;
    input.with = 0;
    input.drop = 0;
    return list != nullptr && (list->items.size() == 3 || list->items.size() == 6) &&
           record::read(list->items[0], input.move_x) &&
           record::read(list->items[1], input.move_z) &&
           record::read(list->items[2], input.buttons) &&
           (list->items.size() == 3 ||
            (record::read(list->items[3], input.use) && record::read(list->items[4], input.with) &&
             record::read(list->items[5], input.drop)));
}

// What is asked of each character is a list of pairs: a character's id and
// what is asked of it, lowest id first.
[[nodiscard]] inline record::Value encode(const Inputs& inputs) {
    record::List list;
    for (const auto& [id, input] : inputs) {
        record::List pair;
        pair.items = {record::value_of(id), encode(input)};
        list.items.emplace_back(std::move(pair));
    }
    return record::Value(std::move(list));
}

[[nodiscard]] inline bool decode(const record::Value& value, Inputs& inputs) {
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
            !decode(pair->items[1], input)) {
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
}

// A character of a snapshot is a map of its fields, with the physics
// engine's state of it as bytes: it is not text.
[[nodiscard]] inline record::Value encode(const Snapshot::Character& character) {
    record::Map map;
    map.set("id", record::value_of(character.id));
    map.set("column", record::value_of(character.column));
    map.set("controller", record::value_of(character.controller));
    map.set("body", record::Value(record::Bytes{.bytes = character.body}));
    return record::Value(std::move(map));
}

[[nodiscard]] inline bool decode(const record::Value& value, Snapshot::Character& character) {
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

// Something an object carries is kept as what it is: a truth, a number,
// text, three numbers for metres, a map with `object` for another object,
// and a place as a place is kept; nothing is nothing.
[[nodiscard]] inline record::Value encode(const Value& value) {
    return std::visit(
        [](const auto& each) {
            using Kind = std::decay_t<decltype(each)>;
            if constexpr (std::same_as<Kind, std::monostate>) {
                return record::Value(record::Nothing{});
            } else if constexpr (std::same_as<Kind, Ref>) {
                record::Map map;
                map.set("object", record::value_of(each.id));
                return record::Value(std::move(map));
            } else {
                return record::value_of(each);
            }
        },
        value);
}

[[nodiscard]] inline bool decode(const record::Value& value, Value& into) {
    const auto read = [&]<typename Kind>(Kind made) {
        const bool good = record::read(value, made);
        into = std::move(made);
        return good;
    };
    if (value.as<record::Nothing>() != nullptr) {
        into = {};
        return true;
    }
    if (value.as<bool>() != nullptr) {
        return read(false);
    }
    if (value.as<std::string>() != nullptr) {
        return read(std::string());
    }
    if (value.as<record::List>() != nullptr) {
        return read(world::Vec3());
    }
    if (const auto* map = value.as<record::Map>()) {
        if (const record::Value* object = map->find("object")) {
            Ref ref;
            const bool good = record::read(*object, ref.id);
            into = ref;
            return good;
        }
        return read(world::Position());
    }
    // A number, however it was written.
    return read(0.0);
}

// What an object carries by name is a map of them.
[[nodiscard]] inline record::Value encode(const Values& values) {
    record::Map map;
    for (const auto& [name, value] : values) {
        map.set(name, encode(value));
    }
    return record::Value(std::move(map));
}

[[nodiscard]] inline bool decode(const record::Value& value, Values& values) {
    const auto* map = value.as<record::Map>();
    if (map == nullptr) {
        return false;
    }
    values.clear();
    bool good = true;
    for (const auto& [name, each] : map->fields()) {
        Value read;
        good = decode(each, read) && good;
        set_value(values, name, std::move(read));
    }
    return good;
}

template <typename Fields> void describe(Fields& fields, Message& message) {
    fields("from", message.from);
    fields("what", message.what);
    fields("with", message.with);
}

template <typename Fields> void describe(Fields& fields, Object& object) {
    fields("id", object.id);
    fields("kind", object.kind);
    fields("owner", object.owner);
    fields("place", object.place);
    fields("carrying", object.carrying);
    fields("velocity", object.velocity);
}

template <typename Fields> void describe(Fields& fields, Rested& rested) {
    fields("column", rested.column);
    fields("carrying", rested.carrying);
    fields("objects", rested.objects);
}

template <typename Fields> void describe(Fields& fields, IdRange& range) {
    fields("first", range.first);
    fields("end", range.end);
}

template <typename Fields> void describe(Fields& fields, ColumnKept& column) {
    fields("column", column.column);
    fields("carrying", column.carrying);
    fields("ids", column.ids);
}

template <typename Fields> void describe(Fields& fields, Due& due) {
    fields("to", due.to);
    fields("message", due.message);
}

template <typename Fields> void describe(Fields& fields, Told& told) {
    fields("column", told.column);
    fields("message", told.message);
}

template <typename Fields> void describe(Fields& fields, ColumnObjects& column) {
    fields("column", column.column);
    fields("carrying", column.carrying);
    fields("ids", column.ids);
    fields("objects", column.objects);
    fields("due", column.due);
    fields("told", column.told);
}

template <typename Fields> void describe(Fields& fields, ObjectsKept& objects) {
    fields("objects", objects.objects);
    fields("columns", objects.columns);
    fields("due", objects.due);
    fields("told", objects.told);
    fields("next_id", objects.next_id);
    fields("free_ids", objects.free_ids);
}

template <typename Fields> void describe(Fields& fields, Snapshot& snapshot) {
    fields("tick", snapshot.tick);
    fields("objects", snapshot.objects);
    fields("characters", snapshot.characters);
}

template <typename Fields> void describe(Fields& fields, Whole& whole) {
    fields("objects", whole.objects);
    fields("characters", whole.characters);
}

} // namespace sim
