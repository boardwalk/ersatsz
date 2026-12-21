// What the things a dungeon is made from are kept as: see world/kept.h.
#pragma once

#include "dungeon/made.h"
#include "world/kept.h"

namespace dungeon {

template <typename Fields> void describe(Fields& fields, Cutting& cutting) {
    fields("length", cutting.length);
    fields("top", cutting.top);
    fields("rims", cutting.rims);
    fields("back", cutting.back);
    fields("out", cutting.out);
    fields("plinth_bottom", cutting.plinth_bottom);
    fields("approach", cutting.approach);
}

} // namespace dungeon
