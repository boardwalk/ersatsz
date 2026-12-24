#pragma once

#include "record/fields.h"
#include "record/value.h"
#include "sim/encoding.h"
#include "sim/hash.h"
#include "sim/object.h"
#include "world/position.h"

#include <bit>
#include <concepts>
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
    StateHasher(std::uint64_t hash, world::Sector from) : hash_(hash), from_(from) {}

    [[nodiscard]] std::uint64_t get_hash() const {
        return hash_;
    }

    template <typename T> void operator()(std::string_view /*name*/, const T& field) {
        add(field);
    }

    void add_bytes(std::string_view bytes) {
        for (const char byte : bytes) {
            hash_ = hash_bytes(hash_, static_cast<unsigned char>(byte), 1);
        }
    }

    template <typename T> void add(const T& field) {
        if constexpr (std::integral<T>) {
            hash_ = hash_bytes(hash_, static_cast<std::uint64_t>(field), sizeof(T));
        } else if constexpr (std::same_as<T, double>) {
            hash_ = hash_bytes(hash_, std::bit_cast<std::uint64_t>(field), sizeof(T));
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
        hash_ = hash_bytes(hash_, list.size(), 4);
        for (const T& each : list) {
            add(each);
        }
    }

    void add(const std::string& text) {
        hash_ = hash_bytes(hash_, text.size(), 4);
        add_bytes(text);
    }

    void add(const world::Vec3& metres) {
        hash_ = hash_metres(hash_, metres);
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
        hash_ = hash_bytes(hash_, values.size(), 4);
        for (const auto& [name, value] : values) {
            add(name);
            hash_ = hash_bytes(hash_, value.index(), 1);
            std::visit([this](const auto& each) { add(each); }, value);
        }
    }

    void add(const ObjectRef& object) {
        add(object.id);
    }

    void add(std::monostate /*nothing*/) {}

private:
    std::uint64_t hash_;
    world::Sector from_;
};

} // namespace sim
