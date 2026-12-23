#include "sim/object.h"

#include <algorithm>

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

} // namespace sim
