// See kept.h.

#include "world/kept.h"

#include <utility>

namespace world {

namespace {

template <typename Part> record::Value three(Part x, Part y, Part z) {
    record::List list;
    list.items = {record::make_value(x), record::make_value(y), record::make_value(z)};
    return record::Value(std::move(list));
}

template <typename Part> bool three_of(const record::Value& value, Part& x, Part& y, Part& z) {
    const auto* list = value.get_if<record::List>();
    return list != nullptr && list->items.size() == 3 && record::read_value(list->items[0], x) &&
           record::read_value(list->items[1], y) && record::read_value(list->items[2], z);
}

} // namespace

record::Value encode(const Cell& cell) {
    return three(cell.x, cell.y, cell.z);
}

bool decode(const record::Value& value, Cell& cell) {
    return three_of(value, cell.x, cell.y, cell.z);
}

record::Value encode(const Sector& sector) {
    return three(sector.x, sector.y, sector.z);
}

bool decode(const record::Value& value, Sector& sector) {
    return three_of(value, sector.x, sector.y, sector.z);
}

record::Value encode(const Vec3& metres) {
    return three(metres.x, metres.y, metres.z);
}

bool decode(const record::Value& value, Vec3& metres) {
    return three_of(value, metres.x, metres.y, metres.z);
}

} // namespace world
