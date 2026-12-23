#pragma once

#include "record/value.h"

#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// What a kind of thing is kept as.
//
// A struct says once what its fields are, each by a name, in a function
// beside it in its own namespace:
//
//   template <typename Fields> void describe(Fields& fields, Player& player) {
//       fields("number", player.number);
//       fields("start", player.start);
//   }
//
// and from that it is written as a map of its fields, and read back from
// one. Reading leaves a field the map has not got as it was, which is as
// it is made, and passes by anything in the map there is no field for. So
// a field can be added to a struct and everything kept before still reads;
// and what a newer program kept, an older one reads what it knows of. A
// name is never used again to mean something else.
//
// Something better kept otherwise than as a map says how itself, with two
// functions in its own namespace:
//
//   record::Value encode(const Cell& cell);
//   bool decode(const record::Value& value, Cell& cell);
//
// Whole numbers, real numbers, truths, text, bytes and values themselves
// are kept as they are; a vector as a list; an optional as what it holds,
// or nothing.
namespace record {

// A thing as a value, to be kept.
template <typename T> [[nodiscard]] Value value_of(const T& thing);

// Makes a thing what a value says it is. False if the value is not what
// such a thing is kept as; the thing may then be changed in part.
template <typename T> [[nodiscard]] bool read(const Value& value, T& thing);

namespace detail {

// What describe is given to write a struct's fields into a map.
struct Putting {
    Map map;

    template <typename T> void operator()(std::string_view name, const T& field) {
        map.set(std::string(name), value_of(field));
    }
};

// What describe is given to read a struct's fields out of a map.
struct Taking {
    const Map& map;
    bool good = true;

    template <typename T> void operator()(std::string_view name, T& field) {
        if (const Value* found = map.find(name)) {
            good = read(*found, field) && good;
        }
    }
};

template <typename T>
concept Described = requires(Putting& putting, T& thing) { describe(putting, thing); };

template <typename T>
concept KeptItself = requires(const T& thing, const Value& value, T& read_into) {
    { encode(thing) } -> std::convertible_to<Value>;
    { decode(value, read_into) } -> std::convertible_to<bool>;
};

template <typename T> struct IsVector : std::false_type {};
template <typename T> struct IsVector<std::vector<T>> : std::true_type {};
template <typename T> struct IsOptional : std::false_type {};
template <typename T> struct IsOptional<std::optional<T>> : std::true_type {};

// A whole number out of a value, if it is one that a T holds.
template <typename T> bool read_whole(const Value& value, T& whole) {
    if (const auto* held = value.as<std::uint64_t>()) {
        if (*held > static_cast<std::uint64_t>(std::numeric_limits<T>::max())) {
            return false;
        }
        whole = static_cast<T>(*held);
        return true;
    }
    const auto* held = value.as<std::int64_t>();
    if (held == nullptr || std::is_unsigned_v<T> ||
        *held < static_cast<std::int64_t>(std::numeric_limits<T>::min())) {
        return false;
    }
    whole = static_cast<T>(*held);
    return true;
}

// A real number out of a value: one of either width, or a whole number,
// as someone writing by hand might put it.
template <typename T> bool read_real(const Value& value, T& real) {
    if (const auto* held = value.as<float>()) {
        real = static_cast<T>(*held);
    } else if (const auto* wide = value.as<double>()) {
        real = static_cast<T>(*wide);
    } else if (const auto* whole = value.as<std::uint64_t>()) {
        real = static_cast<T>(*whole);
    } else if (const auto* below = value.as<std::int64_t>()) {
        real = static_cast<T>(*below);
    } else {
        return false;
    }
    return true;
}

template <typename T> bool read_same(const Value& value, T& thing) {
    const auto* held = value.as<T>();
    if (held != nullptr) {
        thing = *held;
    }
    return held != nullptr;
}

} // namespace detail

template <typename T> Value value_of(const T& thing) {
    if constexpr (std::same_as<T, Value>) {
        return thing;
    } else if constexpr (std::same_as<T, bool> || std::floating_point<T> ||
                         std::same_as<T, std::string> || std::same_as<T, Bytes>) {
        return Value(thing);
    } else if constexpr (std::unsigned_integral<T>) {
        return Value(std::uint64_t{thing});
    } else if constexpr (std::signed_integral<T>) {
        return Value(std::int64_t{thing});
    } else if constexpr (detail::KeptItself<T>) {
        // Before a list of whatever it holds: what says how it is kept is
        // kept that way.
        return encode(thing);
    } else if constexpr (detail::IsVector<T>::value) {
        List list;
        list.items.reserve(thing.size());
        for (const auto& item : thing) {
            list.items.push_back(value_of(item));
        }
        return Value(std::move(list));
    } else if constexpr (detail::IsOptional<T>::value) {
        return thing ? value_of(*thing) : Value(Nothing{});
    } else {
        static_assert(detail::Described<T>, "nothing says what this is kept as");
        detail::Putting putting;
        // What describes a thing is given it to read from here and to
        // write to when it is read back: here it only reads.
        describe(putting, const_cast<T&>(thing)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
        return Value(std::move(putting.map));
    }
}

template <typename T> bool read(const Value& value, T& thing) {
    if constexpr (std::same_as<T, Value>) {
        thing = value;
        return true;
    } else if constexpr (std::same_as<T, bool> || std::same_as<T, std::string> ||
                         std::same_as<T, Bytes>) {
        return detail::read_same(value, thing);
    } else if constexpr (std::integral<T>) {
        return detail::read_whole(value, thing);
    } else if constexpr (std::floating_point<T>) {
        return detail::read_real(value, thing);
    } else if constexpr (detail::KeptItself<T>) {
        return decode(value, thing);
    } else if constexpr (detail::IsVector<T>::value) {
        const auto* list = value.as<List>();
        if (list == nullptr) {
            return false;
        }
        thing.clear();
        thing.resize(list->items.size());
        bool good = true;
        for (std::size_t at = 0; at < thing.size(); ++at) {
            good = read(list->items[at], thing[at]) && good;
        }
        return good;
    } else if constexpr (detail::IsOptional<T>::value) {
        if (value.as<Nothing>() != nullptr) {
            thing.reset();
            return true;
        }
        thing.emplace();
        return read(value, *thing);
    } else {
        static_assert(detail::Described<T>, "nothing says what this is kept as");
        const auto* map = value.as<Map>();
        if (map == nullptr) {
            return false;
        }
        detail::Taking taking{.map = *map};
        describe(taking, thing);
        return taking.good;
    }
}

} // namespace record
