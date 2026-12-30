#pragma once

#include "record/fields.h"
#include "record/value.h"
#include "sim/sim.h"
#include "world/encoding.h"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

// The encoding of the simulation's state, for sending and saving
// (record/fields.h).
namespace sim {

// A list of controls, each a name and its value. Zeros at the end of a value
// are left out.
[[nodiscard]] inline record::Value encode(const Input& input) {
    record::List list;
    for (const Control& control : input.controls) {
        record::List each;
        each.items.push_back(record::make_value(control.name));
        std::size_t count = control.value.size();
        while (count > 1 && control.value.at(count - 1) == 0) {
            count -= 1;
        }
        for (std::size_t part = 0; part < count; ++part) {
            each.items.push_back(record::make_value(control.value.at(part)));
        }
        list.items.emplace_back(std::move(each));
    }
    return record::Value(std::move(list));
}

// Refuses controls that are out of order, at rest or too many, since another
// machine may send anything.
[[nodiscard]] inline bool decode(const record::Value& value, Input& input) {
    const auto* list = value.get_if<record::List>();
    input.controls.clear();
    if (list == nullptr || list->items.size() > kMaxControls) {
        return false;
    }
    for (const record::Value& item : list->items) {
        const auto* each = item.get_if<record::List>();
        Control control;
        if (each == nullptr || each->items.size() < 2 || each->items.size() > 4 ||
            !record::read_value(each->items[0], control.name) || control.name.empty() ||
            control.name.size() > kMaxControlName) {
            return false;
        }
        for (std::size_t part = 1; part < each->items.size(); ++part) {
            if (!record::read_value(each->items[part], control.value.at(part - 1))) {
                return false;
            }
        }
        if (control.value == std::array<std::int16_t, 3>{} ||
            (!input.controls.empty() && input.controls.back().name >= control.name)) {
            return false;
        }
        input.controls.push_back(std::move(control));
    }
    return true;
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
        CharacterId id;
        Input input;
        if (pair == nullptr || pair->items.size() != 2 || !record::read_value(pair->items[0], id) ||
            !decode(pair->items[1], input)) {
            return false;
        }
        inputs[id] = input;
    }
    return true;
}

template <typename Fields> void describe(Fields& fields, Touch& touch) {
    fields("other", touch.other);
    fields("offset", touch.offset);
    fields("impulse", touch.impulse);
    fields("velocity", touch.velocity);
    fields("own_velocity", touch.own_velocity);
    fields("mass", touch.mass);
}

template <typename Fields> void describe(Fields& fields, Snapshot::Body& body) {
    fields("id", body.id);
    fields("column", body.column);
    fields("index", body.index);
    fields("held_controls", body.held_controls);
    fields("touches", body.touches);
    fields("state", body.state);
}

template <typename Fields> void describe(Fields& fields, Snapshot::Contacts& contacts) {
    fields("column", contacts.column);
    fields("state", contacts.state);
}

[[nodiscard]] inline record::Value encode(const Value& value) {
    return std::visit(
        [](const auto& each) {
            using Kind = std::decay_t<decltype(each)>;
            if constexpr (std::same_as<Kind, std::monostate>) {
                return record::Value(record::Null{});
            } else if constexpr (std::same_as<Kind, ObjectId>) {
                record::Map map;
                map.set("object", record::make_value(each));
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
    if (const auto* list = value.get_if<record::List>()) {
        if (list->items.size() == 4) {
            return read(world::Orientation());
        }
        return read(world::Vec3());
    }
    if (const auto* map = value.get_if<record::Map>()) {
        if (const record::Value* object = map->find("object")) {
            ObjectId ref;
            const bool ok = record::read_value(*object, ref);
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
        if (!std::holds_alternative<std::monostate>(read)) {
            values.emplace_back(name, std::move(read));
        }
    }
    // Sorted once, because a map has them in another order.
    std::ranges::sort(values, {}, &Values::value_type::first);
    return ok;
}

template <typename Fields> void describe(Fields& fields, Message& message) {
    fields("from", message.from);
    fields("name", message.name);
    fields("values", message.values);
    fields("is_request", message.is_request);
}

template <typename Fields> void describe(Fields& fields, Object& object) {
    fields("id", object.id);
    fields("kind", object.kind);
    fields("owner", object.owner);
    fields("position", object.position);
    fields("values", object.values);
    fields("velocity", object.velocity);
    fields("orientation", object.orientation);
    fields("angular_velocity", object.angular_velocity);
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

// Takes a type of its own so that columns can also be hashed in place.
template <typename Fields, typename Column> void describe_column(Fields& fields, Column& column) {
    fields("column", column.column);
    fields("values", column.values);
    fields("ids", column.ids);
    fields("objects", column.objects);
    fields("object_messages", column.object_messages);
    fields("column_messages", column.column_messages);
}

template <typename Fields> void describe(Fields& fields, ColumnObjects& column) {
    describe_column(fields, column);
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
    fields("bodies", snapshot.bodies);
    fields("contacts", snapshot.contacts);
}

template <typename Fields> void describe(Fields& fields, ColumnSnapshot& column) {
    fields("objects", column.objects);
    fields("bodies", column.bodies);
    fields("contacts", column.contacts);
}

} // namespace sim
