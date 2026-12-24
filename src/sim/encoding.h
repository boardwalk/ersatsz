#pragma once

#include "record/fields.h"
#include "record/value.h"
#include "sim/sim.h"
#include "world/encoding.h"

#include <concepts>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

// The encoding of the simulation's state, for sending and saving
// (record/fields.h).
namespace sim {

// A list of numbers. The last three are left out if zero.
[[nodiscard]] inline record::Value encode(const Input& input) {
    record::List list;
    list.items = {
        record::make_value(input.move_x),
        record::make_value(input.move_z),
        record::make_value(input.buttons),
    };
    if (input.use != 0 || input.drop != 0) {
        list.items.push_back(record::make_value(input.use));
        list.items.push_back(record::make_value(input.use_with));
        list.items.push_back(record::make_value(input.drop));
    }
    return record::Value(std::move(list));
}

[[nodiscard]] inline bool decode(const record::Value& value, Input& input) {
    const auto* list = value.get_if<record::List>();
    input.use = 0;
    input.use_with = 0;
    input.drop = 0;
    return list != nullptr && (list->items.size() == 3 || list->items.size() == 6) &&
           record::read_value(list->items[0], input.move_x) &&
           record::read_value(list->items[1], input.move_z) &&
           record::read_value(list->items[2], input.buttons) &&
           (list->items.size() == 3 || (record::read_value(list->items[3], input.use) &&
                                        record::read_value(list->items[4], input.use_with) &&
                                        record::read_value(list->items[5], input.drop)));
}

[[nodiscard]] inline record::Value encode(const Inputs& inputs) {
    record::List list;
    for (const auto& [id, input] : inputs) {
        record::List pair;
        pair.items = {record::make_value(id), encode(input)};
        list.items.emplace_back(std::move(pair));
    }
    return record::Value(std::move(list));
}

[[nodiscard]] inline bool decode(const record::Value& value, Inputs& inputs) {
    const auto* list = value.get_if<record::List>();
    if (list == nullptr) {
        return false;
    }
    inputs.clear();
    for (const record::Value& each : list->items) {
        const auto* pair = each.get_if<record::List>();
        CharacterId id = 0;
        Input input;
        if (pair == nullptr || pair->items.size() != 2 || !record::read_value(pair->items[0], id) ||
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
    fields("ticks_on_ground", controller.ticks_on_ground);
    fields("falls", controller.falls);
    fields("portals_used", controller.portals_used);
    fields("facing", controller.facing);
    fields("safe_position", controller.safe_position);
}

[[nodiscard]] inline record::Value encode(const Snapshot::Character& character) {
    record::Map map;
    map.set("id", record::make_value(character.id));
    map.set("column", record::make_value(character.column));
    map.set("controller", record::make_value(character.controller));
    map.set("body", record::Value(record::Bytes{.bytes = character.body}));
    return record::Value(std::move(map));
}

[[nodiscard]] inline bool decode(const record::Value& value, Snapshot::Character& character) {
    const auto* map = value.get_if<record::Map>();
    if (map == nullptr) {
        return false;
    }
    const record::Value* id = map->find("id");
    const record::Value* column = map->find("column");
    const record::Value* controller = map->find("controller");
    const record::Value* body = map->find("body");
    const record::Bytes* bytes = body != nullptr ? body->get_if<record::Bytes>() : nullptr;
    if (id == nullptr || column == nullptr || controller == nullptr || bytes == nullptr ||
        !record::read_value(*id, character.id) || !record::read_value(*column, character.column) ||
        !record::read_value(*controller, character.controller)) {
        return false;
    }
    character.body = bytes->bytes;
    return true;
}

[[nodiscard]] inline record::Value encode(const Value& value) {
    return std::visit(
        [](const auto& each) {
            using Kind = std::decay_t<decltype(each)>;
            if constexpr (std::same_as<Kind, std::monostate>) {
                return record::Value(record::Null{});
            } else if constexpr (std::same_as<Kind, ObjectRef>) {
                record::Map map;
                map.set("object", record::make_value(each.id));
                return record::Value(std::move(map));
            } else {
                return record::make_value(each);
            }
        },
        value);
}

[[nodiscard]] inline bool decode(const record::Value& value, Value& result) {
    const auto read = [&]<typename Kind>(Kind decoded) {
        const bool ok = record::read_value(value, decoded);
        result = std::move(decoded);
        return ok;
    };
    if (value.get_if<record::Null>() != nullptr) {
        result = {};
        return true;
    }
    if (value.get_if<bool>() != nullptr) {
        return read(false);
    }
    if (value.get_if<std::string>() != nullptr) {
        return read(std::string());
    }
    if (value.get_if<record::List>() != nullptr) {
        return read(world::Vec3());
    }
    if (const auto* map = value.get_if<record::Map>()) {
        if (const record::Value* object = map->find("object")) {
            ObjectRef ref;
            const bool ok = record::read_value(*object, ref.id);
            result = ref;
            return ok;
        }
        return read(world::Position());
    }
    return read(0.0);
}

[[nodiscard]] inline record::Value encode(const Values& values) {
    record::Map map;
    for (const auto& [name, value] : values) {
        map.set(name, encode(value));
    }
    return record::Value(std::move(map));
}

[[nodiscard]] inline bool decode(const record::Value& value, Values& values) {
    const auto* map = value.get_if<record::Map>();
    if (map == nullptr) {
        return false;
    }
    values.clear();
    bool ok = true;
    for (const auto& [name, each] : map->get_fields()) {
        Value read;
        ok = decode(each, read) && ok;
        set_value(values, name, std::move(read));
    }
    return ok;
}

template <typename Fields> void describe(Fields& fields, Message& message) {
    fields("from", message.from);
    fields("name", message.name);
    fields("values", message.values);
}

template <typename Fields> void describe(Fields& fields, Object& object) {
    fields("id", object.id);
    fields("kind", object.kind);
    fields("owner", object.owner);
    fields("position", object.position);
    fields("values", object.values);
    fields("velocity", object.velocity);
}

template <typename Fields> void describe(Fields& fields, CharacterObjects& character) {
    fields("character", character.character);
    fields("held_objects", character.held_objects);
}

template <typename Fields> void describe(Fields& fields, ColumnContents& contents) {
    fields("column", contents.column);
    fields("values", contents.values);
    fields("objects", contents.objects);
}

template <typename Fields> void describe(Fields& fields, IdRange& range) {
    fields("first", range.first);
    fields("end", range.end);
}

template <typename Fields> void describe(Fields& fields, ColumnState& column) {
    fields("column", column.column);
    fields("values", column.values);
    fields("ids", column.ids);
}

template <typename Fields> void describe(Fields& fields, ObjectMessage& message) {
    fields("to", message.to);
    fields("message", message.message);
}

template <typename Fields> void describe(Fields& fields, ColumnMessage& message) {
    fields("column", message.column);
    fields("message", message.message);
}

template <typename Fields> void describe(Fields& fields, ColumnObjects& column) {
    fields("column", column.column);
    fields("values", column.values);
    fields("ids", column.ids);
    fields("objects", column.objects);
    fields("object_messages", column.object_messages);
    fields("column_messages", column.column_messages);
}

template <typename Fields> void describe(Fields& fields, ObjectsState& state) {
    fields("objects", state.objects);
    fields("columns", state.columns);
    fields("object_messages", state.object_messages);
    fields("column_messages", state.column_messages);
    fields("next_id", state.next_id);
    fields("free_ids", state.free_ids);
}

template <typename Fields> void describe(Fields& fields, Snapshot& snapshot) {
    fields("tick", snapshot.tick);
    fields("objects", snapshot.objects);
    fields("characters", snapshot.characters);
}

template <typename Fields> void describe(Fields& fields, ColumnSnapshot& column) {
    fields("objects", column.objects);
    fields("characters", column.characters);
}

} // namespace sim
