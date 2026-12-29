
#include "record/value.h"

#include <algorithm>
#include <bit>

namespace record {

namespace {

bool is_before(std::string_view a, std::string_view b) {
    return a.size() != b.size() ? a.size() < b.size() : a < b;
}

} // namespace

bool List::operator==(const List& other) const {
    return items == other.items;
}

std::vector<std::pair<std::string, Value>>::iterator Map::find_position(std::string_view name) {
    return std::ranges::lower_bound(fields_, name, is_before,
                                    &std::pair<std::string, Value>::first);
}

const Value* Map::find(std::string_view name) const {
    const auto found =
        std::ranges::lower_bound(fields_, name, is_before, &std::pair<std::string, Value>::first);
    return found != fields_.end() && found->first == name ? &found->second : nullptr;
}

void Map::set(std::string name, Value value) {
    const auto found = find_position(name);
    if (found != fields_.end() && found->first == name) {
        found->second = std::move(value);
    } else {
        fields_.emplace(found, std::move(name), std::move(value));
    }
}

bool Map::append(std::string name, Value value) {
    if (!fields_.empty() && !is_before(fields_.back().first, name)) {
        return false;
    }
    fields_.emplace_back(std::move(name), std::move(value));
    return true;
}

bool Map::operator==(const Map& other) const {
    return fields_ == other.fields_;
}

Value::Value(std::int64_t integer) {
    if (integer < 0) {
        content_ = integer;
    } else {
        content_ = static_cast<std::uint64_t>(integer);
    }
}

bool Value::operator==(const Value& other) const {
    if (content_.index() != other.content_.index()) {
        return false;
    }
    if (const auto* number = get_if<float>()) {
        return std::bit_cast<std::uint32_t>(*number) ==
               std::bit_cast<std::uint32_t>(*other.get_if<float>());
    }
    if (const auto* number = get_if<double>()) {
        return std::bit_cast<std::uint64_t>(*number) ==
               std::bit_cast<std::uint64_t>(*other.get_if<double>());
    }
    return content_ == other.content_;
}

} // namespace record
