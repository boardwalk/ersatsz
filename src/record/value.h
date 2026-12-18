#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Records: what is kept in the store, and what is to go between machines.
//
// A record is a value, and a value is one of a few kinds: nothing, a truth,
// a whole number, a real number, text, bytes, a list of values, or a map of
// values by name. That is enough to say what anything is made of, and a
// value says of itself which kind it is: so whatever is kept can be read,
// shown and changed by something that has never heard of it (see
// record/text.h and the ersatsz-store tool), and a value that may be
// anything, as a script's may, is kept as readily as one whose kind is
// known beforehand.
//
// Values are kept as CBOR, RFC 8949: see record/cbor.h. What a kind of
// thing in the game is kept as, a struct says once: see record/fields.h.
namespace record {

class Value;

// Some bytes that are not text.
struct Bytes {
    std::string bytes;

    bool operator==(const Bytes&) const = default;
};

struct List {
    std::vector<Value> items;

    bool operator==(const List& other) const;
};

// Values by name: each name once, in the order that CBOR's rule for writing
// the same map always the same way puts them, shorter names first and names
// of a length by their bytes.
class Map {
public:
    // The value of a name, if it has one.
    [[nodiscard]] const Value* find(std::string_view name) const;
    // Gives a name a value, in place of any it had.
    void set(std::string name, Value value);

    [[nodiscard]] const std::vector<std::pair<std::string, Value>>& fields() const {
        return fields_;
    }

    bool operator==(const Map& other) const;

private:
    std::vector<std::pair<std::string, Value>>::iterator place(std::string_view name);

    std::vector<std::pair<std::string, Value>> fields_;
};

// Nothing: a value that says there is none.
struct Nothing {
    bool operator==(const Nothing&) const = default;
};

class Value {
public:
    // A whole number below nought is held as an int64_t, and any other as a
    // uint64_t; a real number as the float or the double it was given as.
    using Held = std::variant<Nothing, bool, std::uint64_t, std::int64_t, float, double,
                              std::string, Bytes, List, Map>;

    Value() = default;
    explicit Value(Nothing nothing) : held_(nothing) {}
    explicit Value(bool truth) : held_(truth) {}
    explicit Value(std::uint64_t whole) : held_(whole) {}
    explicit Value(std::int64_t whole);
    explicit Value(float real) : held_(real) {}
    explicit Value(double real) : held_(real) {}
    explicit Value(std::string text) : held_(std::move(text)) {}
    explicit Value(const char* text) : held_(std::string(text)) {}
    explicit Value(Bytes bytes) : held_(std::move(bytes)) {}
    explicit Value(List list) : held_(std::move(list)) {}
    explicit Value(Map map) : held_(std::move(map)) {}

    [[nodiscard]] const Held& held() const {
        return held_;
    }
    // What it holds if it is of a kind, and nothing if it is not.
    template <typename Kind> [[nodiscard]] const Kind* as() const {
        return std::get_if<Kind>(&held_);
    }

    // Two real numbers are the same if their bits are: nought is not minus
    // nought, and what is not a number is itself.
    bool operator==(const Value& other) const;

private:
    Held held_;
};

} // namespace record
