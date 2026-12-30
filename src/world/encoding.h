#pragma once

#include "record/fields.h"
#include "record/value.h"
#include "world/orientation.h"
#include "world/position.h"

// Saves and sends positions, boxes and areas. Cells, sectors and vectors are lists of
// three numbers, and a cell of the ground is a list of two.
namespace world {

[[nodiscard]] record::Value encode(const Cell& cell);
[[nodiscard]] bool decode(const record::Value& value, Cell& cell);
[[nodiscard]] record::Value encode(const FlatCell& cell);
[[nodiscard]] bool decode(const record::Value& value, FlatCell& cell);
[[nodiscard]] record::Value encode(const Sector& sector);
// Refuses a sector without an id.
[[nodiscard]] bool decode(const record::Value& value, Sector& sector);
[[nodiscard]] record::Value encode(const Vec3& vector);
// Refuses a vector that is not usable, as a machine that sends one may want.
[[nodiscard]] bool decode(const record::Value& value, Vec3& vector);

// Four numbers. A length that is not one is put right.
[[nodiscard]] record::Value encode(const Orientation& orientation);
[[nodiscard]] bool decode(const record::Value& value, Orientation& orientation);

template <typename Fields> void describe(Fields& fields, Position& position) {
    fields("sector", position.sector);
    fields("offset", position.offset);
}

template <typename Fields> void describe(Fields& fields, Box& box) {
    fields("low", box.low);
    fields("size", box.size);
}

template <typename Fields> void describe(Fields& fields, Area& area) {
    fields("low", area.low);
    fields("size", area.size);
}

} // namespace world
