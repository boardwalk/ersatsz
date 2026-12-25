#include "sim/object.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace sim {

const Value* find_value(const Values& values, std::string_view name) {
    const auto at = std::ranges::lower_bound(values, name, {}, &Values::value_type::first);
    return at != values.end() && at->first == name ? &at->second : nullptr;
}

void set_value(Values& values, std::string_view name, Value value) {
    const auto at = std::ranges::lower_bound(values, name, {}, &Values::value_type::first);
    const bool there = at != values.end() && at->first == name;
    if (std::holds_alternative<std::monostate>(value)) {
        if (there) {
            values.erase(at);
        }
    } else if (there) {
        at->second = std::move(value);
    } else {
        values.emplace(at, std::string(name), std::move(value));
    }
}

namespace {

bool is_valid_value(const Value& value, ValueType type) {
    constexpr std::size_t kLongestText = 256;
    switch (type) {
    case ValueType::Boolean:
        return std::holds_alternative<bool>(value);
    case ValueType::Number: {
        const double* number = std::get_if<double>(&value);
        return number != nullptr && std::isfinite(*number);
    }
    case ValueType::String: {
        const std::string* text = std::get_if<std::string>(&value);
        return text != nullptr && text->size() <= kLongestText;
    }
    case ValueType::Vector: {
        const world::Vec3* metres = std::get_if<world::Vec3>(&value);
        return metres != nullptr && std::isfinite(metres->x) && std::isfinite(metres->y) &&
               std::isfinite(metres->z);
    }
    case ValueType::Object: {
        const ObjectRef* object = std::get_if<ObjectRef>(&value);
        return object != nullptr && object->id != 0;
    }
    }
    return false;
}

} // namespace

bool is_current(const Values& read_values, const Values& values) {
    return std::ranges::all_of(read_values, [&](const auto& read) {
        const Value* now = find_value(values, read.first);
        return now != nullptr ? *now == read.second
                              : std::holds_alternative<std::monostate>(read.second);
    });
}

bool is_valid_request(const RequestTypes& types, std::string_view name, const Values& values) {
    const auto request = types.find(name);
    if (request == types.end() || values.size() != request->second.size()) {
        return false;
    }
    // Both are in order of name, and the values have as many as they should.
    return std::ranges::equal(values, request->second, [](const auto& given, const auto& expected) {
        return given.first == expected.first && is_valid_value(given.second, expected.second);
    });
}

} // namespace sim
