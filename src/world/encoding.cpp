
#include "world/encoding.h"

#include <cmath>
#include <utility>

namespace world {

namespace {

template <typename Part> record::Value write_triple(Part x, Part y, Part z) {
    record::List list;
    list.items = {record::make_value(x), record::make_value(y), record::make_value(z)};
    return record::Value(std::move(list));
}

template <typename Part> bool read_triple(const record::Value& value, Part& x, Part& y, Part& z) {
    const auto* list = value.get_if<record::List>();
    return list != nullptr && list->items.size() == 3 && record::read_value(list->items[0], x) &&
           record::read_value(list->items[1], y) && record::read_value(list->items[2], z);
}

} // namespace

record::Value encode(const Cell& cell) {
    return write_triple(cell.x, cell.y, cell.z);
}

bool decode(const record::Value& value, Cell& cell) {
    return read_triple(value, cell.x, cell.y, cell.z);
}

record::Value encode(const FlatCell& cell) {
    record::List list;
    list.items = {record::make_value(cell.x), record::make_value(cell.z)};
    return record::Value(std::move(list));
}

bool decode(const record::Value& value, FlatCell& cell) {
    const auto* list = value.get_if<record::List>();
    return list != nullptr && list->items.size() == 2 &&
           record::read_value(list->items[0], cell.x) && record::read_value(list->items[1], cell.z);
}

record::Value encode(const Sector& sector) {
    return write_triple(sector.x, sector.y, sector.z);
}

bool decode(const record::Value& value, Sector& sector) {
    return read_triple(value, sector.x, sector.y, sector.z) && is_valid(sector);
}

record::Value encode(const Vec3& vector) {
    return write_triple(vector.x, vector.y, vector.z);
}

bool decode(const record::Value& value, Vec3& vector) {
    return read_triple(value, vector.x, vector.y, vector.z) && is_usable(vector);
}

record::Value encode(const Orientation& orientation) {
    record::List list;
    list.items = {
        record::make_value(orientation.x),
        record::make_value(orientation.y),
        record::make_value(orientation.z),
        record::make_value(orientation.w),
    };
    return record::Value(std::move(list));
}

bool decode(const record::Value& value, Orientation& orientation) {
    const auto* list = value.get_if<record::List>();
    if (list == nullptr || list->items.size() != 4 ||
        !record::read_value(list->items[0], orientation.x) ||
        !record::read_value(list->items[1], orientation.y) ||
        !record::read_value(list->items[2], orientation.z) ||
        !record::read_value(list->items[3], orientation.w)) {
        return false;
    }
    // One that is right already must not change, or machines would differ.
    const auto [x, y, z, w] = orientation;
    if (!(std::abs((x * x) + (y * y) + (z * z) + (w * w) - 1.0F) < 1.0e-4F)) {
        orientation = normalize(orientation);
    }
    return true;
}

} // namespace world
