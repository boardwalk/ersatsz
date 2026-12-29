#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Values that can be stored or sent. docs/saved-world.md explains how they are
// encoded.
namespace record {

class Value;

struct Bytes {
    std::string bytes;

    bool operator==(const Bytes&) const = default;
};

struct List {
    std::vector<Value> items;

    bool operator==(const List& other) const;
};

// Sorted as CBOR requires: shorter names first, and then by their bytes.
class Map {
public:
    [[nodiscard]] const Value* find(std::string_view name) const;
    void set(std::string name, Value value);
    // Returns false if the name does not come after all others, by length and then by
    // bytes.
    [[nodiscard]] bool append(std::string name, Value value);

    [[nodiscard]] const std::vector<std::pair<std::string, Value>>& get_fields() const {
        return fields_;
    }

    bool operator==(const Map& other) const;

private:
    std::vector<std::pair<std::string, Value>>::iterator find_position(std::string_view name);

    std::vector<std::pair<std::string, Value>> fields_;
};

struct Null {
    bool operator==(const Null&) const = default;
};

class Value {
public:
    using Content = std::variant<Null, bool, std::uint64_t, std::int64_t, float, double,
                                 std::string, Bytes, List, Map>;

    Value() = default;
    explicit Value(Null null) : content_(null) {}
    explicit Value(bool boolean) : content_(boolean) {}
    explicit Value(std::uint64_t integer) : content_(integer) {}
    // Stored as unsigned unless it is negative.
    explicit Value(std::int64_t integer);
    explicit Value(float number) : content_(number) {}
    explicit Value(double number) : content_(number) {}
    explicit Value(std::string text) : content_(std::move(text)) {}
    explicit Value(const char* text) : content_(std::string(text)) {}
    explicit Value(Bytes bytes) : content_(std::move(bytes)) {}
    explicit Value(List list) : content_(std::move(list)) {}
    explicit Value(Map map) : content_(std::move(map)) {}

    [[nodiscard]] const Content& get_content() const {
        return content_;
    }
    template <typename Kind> [[nodiscard]] const Kind* get_if() const {
        return std::get_if<Kind>(&content_);
    }

    // Compares floats by their bits, so 0.0 differs from -0.0, and a NaN
    // equals itself.
    bool operator==(const Value& other) const;

private:
    Content content_;
};

} // namespace record
