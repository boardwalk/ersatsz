#pragma once

#include "record/fields.h"
#include "record/value.h"
#include "world/position.h"

// What the things of the world are kept as: see record/fields.h. Anything
// that keeps one, in a store or to send it, includes this.
//
// A cell, a sector and a step in metres are each a list of three numbers,
// east, up and south; everything else is a map of its fields by name.
namespace world {

[[nodiscard]] record::Value encode(const Cell& cell);
[[nodiscard]] bool decode(const record::Value& value, Cell& cell);
[[nodiscard]] record::Value encode(const Sector& sector);
[[nodiscard]] bool decode(const record::Value& value, Sector& sector);
[[nodiscard]] record::Value encode(const Vec3& metres);
[[nodiscard]] bool decode(const record::Value& value, Vec3& metres);

template <typename Fields> void describe(Fields& fields, Position& position) {
    fields("sector", position.sector);
    fields("offset", position.offset);
}

template <typename Fields> void describe(Fields& fields, Box& box) {
    fields("low", box.low);
    fields("size", box.size);
}

} // namespace world
