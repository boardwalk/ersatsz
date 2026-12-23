// What the things a dungeon is made from are kept as: see world/kept.h.
#pragma once

#include "dungeon/made.h"
#include "world/kept.h"

namespace dungeon {

template <typename Fields> void describe(Fields& fields, Cutting& cutting) {
    fields("length", cutting.length);
    fields("ramp_top", cutting.ramp_top);
    fields("wall_tops", cutting.wall_tops);
    fields("back_top", cutting.back_top);
    fields("exit", cutting.exit);
    fields("plinth_bottom", cutting.plinth_bottom);
    fields("approach", cutting.approach);
}

} // namespace dungeon
