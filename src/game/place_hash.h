#pragma once

#include "places/places.h"
#include "sim/hash.h"
#include "world/encoding.h"

#include <cstdint>
#include <string_view>
#include <variant>

// The hash of everything that the scripts gave a place. The host saves it, to notice
// when a place is no longer what it was (docs/world.md).
namespace game {

namespace detail {

inline void add_to_hash(sim::Hasher& hasher, std::string_view text) {
    hasher.add_number(text.size());
    hasher.add_bytes(text);
}

inline void add_to_hash(sim::Hasher& hasher, world::Cell cell) {
    hasher.add_number(cell.x);
    hasher.add_number(cell.y);
    hasher.add_number(cell.z);
}

inline void add_to_hash(sim::Hasher& hasher, const world::Vec3& vector) {
    hasher.add_number(vector.x);
    hasher.add_number(vector.y);
    hasher.add_number(vector.z);
}

inline void add_to_hash(sim::Hasher& hasher, const world::Orientation& orientation) {
    hasher.add_number(orientation.x);
    hasher.add_number(orientation.y);
    hasher.add_number(orientation.z);
    hasher.add_number(orientation.w);
}

inline void add_to_hash(sim::Hasher& hasher, const world::Position& position) {
    hasher.add_number(position.sector.x);
    hasher.add_number(position.sector.y);
    hasher.add_number(position.sector.z);
    add_to_hash(hasher, position.offset);
}

inline void add_to_hash(sim::Hasher& hasher, const world::Box& box) {
    add_to_hash(hasher, box.low);
    add_to_hash(hasher, box.size);
}

inline void add_to_hash(sim::Hasher& hasher, bool value) {
    hasher.add_number(value);
}

inline void add_to_hash(sim::Hasher& hasher, double value) {
    hasher.add_number(value);
}

inline void add_to_hash(sim::Hasher& hasher, const decltype(world::LevelObject::values)& values) {
    hasher.add_number(values.size());
    for (const auto& [name, value] : values) {
        add_to_hash(hasher, name);
        hasher.add_number(value.index());
        std::visit([&hasher](const auto& held) { add_to_hash(hasher, held); }, value);
    }
}

} // namespace detail

[[nodiscard]] inline std::uint64_t make_place_hash(const places::Place& place) {
    sim::Hasher hasher;
    hasher.add_number(place.dungeon.pieces.size());
    for (const world::Piece& piece : place.dungeon.pieces) {
        hasher.add_number(static_cast<std::uint8_t>(piece.shape));
        hasher.add_number(static_cast<std::uint8_t>(piece.surface));
        hasher.add_number(static_cast<std::uint8_t>(piece.high_side));
        detail::add_to_hash(hasher, piece.position);
        detail::add_to_hash(hasher,
                            world::Cell(piece.rotation.x, piece.rotation.y, piece.rotation.z));
        hasher.add_number(piece.rotation.w);
        detail::add_to_hash(hasher, piece.size);
    }
    hasher.add_number(place.dungeon.objects.size());
    for (const world::LevelObject& object : place.dungeon.objects) {
        detail::add_to_hash(hasher, object.kind);
        detail::add_to_hash(hasher, object.position);
        detail::add_to_hash(hasher, object.values);
        detail::add_to_hash(hasher, object.orientation);
    }
    const dungeon::Outside& outside = place.outside;
    detail::add_to_hash(hasher, outside.inside);
    for (const std::vector<world::Area>* areas : {&outside.holes, &outside.blocked}) {
        hasher.add_number(areas->size());
        for (const world::Area& area : *areas) {
            detail::add_to_hash(hasher, world::make_cell(area.low));
            detail::add_to_hash(hasher, world::make_cell(area.size));
        }
    }
    detail::add_to_hash(hasher, outside.entrance);
    detail::add_to_hash(hasher, outside.values);
    return hasher.get_hash();
}

} // namespace game
