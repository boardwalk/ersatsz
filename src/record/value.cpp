// See value.h.

#include "record/value.h"

#include <algorithm>
#include <bit>

namespace record {

namespace {

// The order of a map's names: shorter first, and those of a length by their
// bytes.
bool before(std::string_view a, std::string_view b) {
    return a.size() != b.size() ? a.size() < b.size() : a < b;
}

} // namespace

bool List::operator==(const List& other) const {
    return items == other.items;
}

std::vector<std::pair<std::string, Value>>::iterator Map::place(std::string_view name) {
    return std::ranges::lower_bound(fields_, name, before, &std::pair<std::string, Value>::first);
}

const Value* Map::find(std::string_view name) const {
    const auto at =
        std::ranges::lower_bound(fields_, name, before, &std::pair<std::string, Value>::first);
    return at != fields_.end() && at->first == name ? &at->second : nullptr;
}

void Map::set(std::string name, Value value) {
    const auto at = place(name);
    if (at != fields_.end() && at->first == name) {
        at->second = std::move(value);
    } else {
        fields_.emplace(at, std::move(name), std::move(value));
    }
}

bool Map::operator==(const Map& other) const {
    return fields_ == other.fields_;
}

Value::Value(std::int64_t whole) {
    if (whole < 0) {
        held_ = whole;
    } else {
        held_ = static_cast<std::uint64_t>(whole);
    }
}

bool Value::operator==(const Value& other) const {
    if (held_.index() != other.held_.index()) {
        return false;
    }
    if (const auto* real = as<float>()) {
        return std::bit_cast<std::uint32_t>(*real) ==
               std::bit_cast<std::uint32_t>(*other.as<float>());
    }
    if (const auto* real = as<double>()) {
        return std::bit_cast<std::uint64_t>(*real) ==
               std::bit_cast<std::uint64_t>(*other.as<double>());
    }
    return held_ == other.held_;
}

} // namespace record
