#pragma once

#include "record/value.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// Converts structs and other types to values and back. Types provide a
// describe() function, or encode() and decode(). docs/saved-world.md has
// examples.
namespace record {

template <typename T> [[nodiscard]] Value make_value(const T& object);

// Returns false if the value does not fit. Then `object` may be partly
// changed.
template <typename T> [[nodiscard]] bool read_value(const Value& value, T& object);

namespace detail {

// These two are the `fields` that describe() gets.
struct FieldWriter {
    Map map;

    template <typename T> void operator()(std::string_view name, const T& field) {
        map.set(std::string(name), make_value(field));
    }

    // Leaves the field out while it is empty, which is what a reader takes a missing
    // one for. For messages that are sent very often.
    template <typename T> void add_unless_empty(std::string_view name, const T& field) {
        if (!std::empty(field)) {
            (*this)(name, field);
        }
    }
    template <typename T>
    void add_unless_empty(std::string_view name, const std::optional<T>& field) {
        if (field) {
            (*this)(name, field);
        }
    }
};

struct FieldReader {
    const Map& map;
    bool valid = true;

    template <typename T> void operator()(std::string_view name, T& field) {
        if (const Value* found = map.find(name)) {
            valid = read_value(*found, field) && valid;
        }
    }

    template <typename T> void add_unless_empty(std::string_view name, T& field) {
        (*this)(name, field);
    }
};

template <typename T>
concept HasDescribe = requires(FieldWriter& writer, T& object) { describe(writer, object); };

template <typename T>
concept HasEncode = requires(const T& object, const Value& value, T& target) {
    { encode(object) } -> std::convertible_to<Value>;
    { decode(value, target) } -> std::convertible_to<bool>;
};

template <typename T> struct IsVector : std::false_type {};
template <typename T> struct IsVector<std::vector<T>> : std::true_type {};
template <typename T> struct IsByteArray : std::false_type {};
template <std::size_t Size> struct IsByteArray<std::array<std::uint8_t, Size>> : std::true_type {};
template <typename T> struct IsOptional : std::false_type {};
template <typename T> struct IsOptional<std::optional<T>> : std::true_type {};

template <typename T> bool read_integer(const Value& value, T& integer) {
    if (const auto* stored = value.get_if<std::uint64_t>()) {
        if (*stored > static_cast<std::uint64_t>(std::numeric_limits<T>::max())) {
            return false;
        }
        integer = static_cast<T>(*stored);
        return true;
    }
    const auto* stored = value.get_if<std::int64_t>();
    if (stored == nullptr || std::is_unsigned_v<T> ||
        *stored < static_cast<std::int64_t>(std::numeric_limits<T>::min())) {
        return false;
    }
    integer = static_cast<T>(*stored);
    return true;
}

// Also accepts integers, which people may write by hand.
template <typename T> bool read_float(const Value& value, T& number) {
    if (const auto* stored = value.get_if<float>()) {
        number = static_cast<T>(*stored);
    } else if (const auto* wide = value.get_if<double>()) {
        number = static_cast<T>(*wide);
    } else if (const auto* integer = value.get_if<std::uint64_t>()) {
        number = static_cast<T>(*integer);
    } else if (const auto* negative = value.get_if<std::int64_t>()) {
        number = static_cast<T>(*negative);
    } else {
        return false;
    }
    return true;
}

template <typename T> bool read_exact(const Value& value, T& object) {
    const auto* stored = value.get_if<T>();
    if (stored != nullptr) {
        object = *stored;
    }
    return stored != nullptr;
}

} // namespace detail

template <typename T> Value make_value(const T& object) {
    if constexpr (std::same_as<T, Value>) {
        return object;
    } else if constexpr (std::same_as<T, bool> || std::floating_point<T> ||
                         std::same_as<T, std::string> || std::same_as<T, Bytes>) {
        return Value(object);
    } else if constexpr (std::unsigned_integral<T>) {
        return Value(std::uint64_t{object});
    } else if constexpr (std::signed_integral<T>) {
        return Value(std::int64_t{object});
    } else if constexpr (detail::HasEncode<T>) {
        return encode(object);
    } else if constexpr (detail::IsVector<T>::value) {
        List list;
        list.items.reserve(object.size());
        for (const auto& item : object) {
            list.items.push_back(make_value(item));
        }
        return Value(std::move(list));
    } else if constexpr (detail::IsOptional<T>::value) {
        return object ? make_value(*object) : Value(Null{});
    } else if constexpr (detail::IsByteArray<T>::value) {
        return Value(Bytes{.bytes = std::string(object.begin(), object.end())});
    } else if constexpr (std::is_empty_v<T>) {
        return Value(Map());
    } else {
        static_assert(detail::HasDescribe<T>, "this type has no describe() or encode()");
        detail::FieldWriter writer;
        // describe() also serves for reading, so it takes an object that can
        // be changed. It does not change it here.
        describe(writer, const_cast<T&>(object)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
        return Value(std::move(writer.map));
    }
}

template <typename T> bool read_value(const Value& value, T& object) {
    if constexpr (std::same_as<T, Value>) {
        object = value;
        return true;
    } else if constexpr (std::same_as<T, bool> || std::same_as<T, std::string> ||
                         std::same_as<T, Bytes>) {
        return detail::read_exact(value, object);
    } else if constexpr (std::integral<T>) {
        return detail::read_integer(value, object);
    } else if constexpr (std::floating_point<T>) {
        return detail::read_float(value, object);
    } else if constexpr (detail::HasEncode<T>) {
        return decode(value, object);
    } else if constexpr (detail::IsVector<T>::value) {
        const auto* list = value.get_if<List>();
        if (list == nullptr) {
            return false;
        }
        object.clear();
        object.resize(list->items.size());
        bool valid = true;
        for (auto&& [item, each] : std::views::zip(list->items, object)) {
            valid = read_value(item, each) && valid;
        }
        return valid;
    } else if constexpr (detail::IsOptional<T>::value) {
        if (value.get_if<Null>() != nullptr) {
            object.reset();
            return true;
        }
        object.emplace();
        return read_value(value, *object);
    } else if constexpr (detail::IsByteArray<T>::value) {
        const auto* stored = value.get_if<Bytes>();
        if (stored == nullptr || stored->bytes.size() != object.size()) {
            return false;
        }
        std::ranges::copy(stored->bytes, object.begin());
        return true;
    } else if constexpr (std::is_empty_v<T>) {
        return value.get_if<Map>() != nullptr;
    } else {
        static_assert(detail::HasDescribe<T>, "this type has no describe() or encode()");
        const auto* map = value.get_if<Map>();
        if (map == nullptr) {
            return false;
        }
        detail::FieldReader reader{.map = *map};
        describe(reader, object);
        return reader.valid;
    }
}

} // namespace record
