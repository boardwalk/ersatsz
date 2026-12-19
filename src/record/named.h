#pragma once

#include "record/fields.h"
#include "record/value.h"

#include <string>
#include <utility>
#include <variant>

// One of several kinds of thing, kept so that which it is can be read
// back: a list of the kind's name and what the thing holds.
//
// Each kind says its own name, once, beside what it is:
//
//   struct Welcome {
//       static constexpr std::string_view kName = "welcome";
//       ...
//   };
//
// and says what it holds as anything kept does (record/fields.h). So a
// kind is added by writing it and putting it among the others, and nothing
// that keeps or reads them is told of it.
namespace record {

// One of the kinds a variant may hold, as a value.
template <typename... Each> [[nodiscard]] Value named_of(const std::variant<Each...>& any) {
    return std::visit(
        [](const auto& each) {
            List list;
            list.items.emplace_back(std::string(each.kName));
            list.items.push_back(value_of(each));
            return Value(std::move(list));
        },
        any);
}

namespace detail {

template <typename One, typename Any>
void read_one(std::string_view name, const Value& value, Any& any, bool& done) {
    if (!done && name == One::kName) {
        One one;
        if (read(value, one)) {
            any = std::move(one);
            done = true;
        }
    }
}

} // namespace detail

// Makes a variant what a value says: whichever of its kinds has the name
// the value begins with. False if the value is not a name and a thing,
// the name is no kind's, or the thing is not what that kind holds.
template <typename... Each>
[[nodiscard]] bool read_named(const Value& value, std::variant<Each...>& any) {
    const auto* list = value.as<List>();
    const auto* name = list != nullptr && list->items.size() == 2
                           ? list->items[0].template as<std::string>()
                           : nullptr;
    if (name == nullptr) {
        return false;
    }
    bool done = false;
    (detail::read_one<Each>(*name, list->items[1], any, done), ...);
    return done;
}

} // namespace record
