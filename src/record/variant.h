#pragma once

#include "record/fields.h"
#include "record/value.h"

#include <string>
#include <utility>
#include <variant>

// A variant as a list of two: the kName of the type that it holds, and the
// value.
namespace record {

template <typename... Types>
[[nodiscard]] Value make_variant_value(const std::variant<Types...>& variant) {
    return std::visit(
        [](const auto& each) {
            List list;
            list.items.emplace_back(std::string(each.kName));
            list.items.push_back(make_value(each));
            return Value(std::move(list));
        },
        variant);
}

namespace detail {

template <typename Alternative, typename Variant>
void read_alternative(std::string_view name, const Value& value, Variant& variant, bool& done) {
    if (!done && name == Alternative::kName) {
        Alternative alternative;
        if (read_value(value, alternative)) {
            variant = std::move(alternative);
            done = true;
        }
    }
}

} // namespace detail

// Returns false if no type has that name, or the value does not fit it.
template <typename... Types>
[[nodiscard]] bool read_variant_value(const Value& value, std::variant<Types...>& variant) {
    const auto* list = value.get_if<List>();
    const auto* name = list != nullptr && list->items.size() == 2
                           ? list->items[0].template get_if<std::string>()
                           : nullptr;
    if (name == nullptr) {
        return false;
    }
    bool done = false;
    (detail::read_alternative<Types>(*name, list->items[1], variant, done), ...);
    return done;
}

} // namespace record
