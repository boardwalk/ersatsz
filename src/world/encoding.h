#pragma once

#include "record/fields.h"
#include "record/value.h"
#include "world/position.h"

// Saves and sends positions and boxes. Cells, sectors and vectors are lists of
// three numbers.
namespace world {

[[nodiscard]] record::Value encode(const Cell& cell);
[[nodiscard]] bool decode(const record::Value& value, Cell& cell);
[[nodiscard]] record::Value encode(const Sector& sector);
[[nodiscard]] bool decode(const record::Value& value, Sector& sector);
[[nodiscard]] record::Value encode(const Vec3& vector);
[[nodiscard]] bool decode(const record::Value& value, Vec3& vector);

template <typename Fields> void describe(Fields& fields, Position& position) {
    fields("sector", position.sector);
    fields("offset", position.offset);
}

template <typename Fields> void describe(Fields& fields, Box& box) {
    fields("low", box.low);
    fields("size", box.size);
}

} // namespace world
