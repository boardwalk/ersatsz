#pragma once

#include "record/fields.h"
#include "sim/encoding.h"
#include "sim/hash.h"
#include "sim/object.h"
#include "world/orientation.h"
#include "world/position.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

namespace sim {

// Hashes the fields that describe() lists, so that whatever is saved is also
// hashed. Positions are relative to a sector, and pointers are followed.
class StateHasher {
public:
    explicit StateHasher(world::Sector from) : from_(from) {}

    [[nodiscard]] std::uint64_t get_hash() const {
        return hasher_.get_hash();
    }

    template <typename T> void operator()(std::string_view /*name*/, const T& field) {
        add(field);
    }

    void add_bytes(std::string_view bytes) {
        hasher_.add_bytes(bytes);
    }

    template <typename T> void add(const T& field) {
        if constexpr (std::is_arithmetic_v<T>) {
            hasher_.add_number(field);
        } else if constexpr (std::is_pointer_v<T>) {
            add(*field);
        } else if constexpr (requires { add_to_hash(*this, field); }) {
            add_to_hash(*this, field);
        } else {
            static_assert(record::detail::HasDescribe<T>, "this type cannot be hashed");
            // As in record::make_value(), describe() does not change it.
            describe(*this, const_cast<T&>(field)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
        }
    }

    template <typename T> void add(const std::vector<T>& list) {
        add_count(list.size());
        for (const T& each : list) {
            add(each);
        }
    }

    void add(const std::string& text) {
        add_count(text.size());
        add_bytes(text);
    }

    void add(const world::Vec3& metres) {
        add(metres.x);
        add(metres.y);
        add(metres.z);
    }

    void add(const world::Orientation& orientation) {
        add(orientation.x);
        add(orientation.y);
        add(orientation.z);
        add(orientation.w);
    }

    void add(const world::Sector& sector) {
        add(sector.x - from_.x);
        add(sector.y - from_.y);
        add(sector.z - from_.z);
    }

    // A held object has an empty position, which is not relative to anything.
    void add(const world::Position& position) {
        if (position != world::Position()) {
            add(position.sector);
            add(position.offset);
        }
    }

    void add(const Values& values) {
        add_count(values.size());
        for (const auto& [name, value] : values) {
            add(name);
            add(static_cast<std::uint8_t>(value.index()));
            std::visit([this](const auto& each) { add(each); }, value);
        }
    }

    void add(const ObjectId& object) {
        add(object.value);
    }

    void add(std::monostate /*nothing*/) {}

private:
    void add_count(std::size_t count) {
        add(static_cast<std::uint32_t>(count));
    }

    Hasher hasher_;
    world::Sector from_;
};

} // namespace sim
