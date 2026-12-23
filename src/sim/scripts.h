#pragma once

#include "sim/object.h"

#include <filesystem>
#include <string>

namespace sim {

// The kinds that are scripts: every NAME.luau in a folder is the rule of
// the kind NAME. A script gives back a table with either or both of a step
// function, which has a turn for each object of the kind each tick, and a
// used function, which has one when a player's character uses the object:
//
//     local types = require("@sim")
//
//     local kind: types.Kind<{ lock: number }> = {
//         step = function(self, sim)
//             ...
//         end,
//         used = function(self, sim, who, with)
//             ...
//         end,
//     }
//     return kind
//
// What each of these is, and what can be asked of it, is said once, in the
// types written for the scripts (script_types, assets/types/sim.luau).
// `self` is the object whose turn it is, and `sim` is the simulation. Both
// are handles: nothing of the simulation is kept in the script, and every
// read and every change crosses into the simulation itself. All that a
// turn asks for is done as the tick ends, or none of it is (sim/object.h);
// but for self:go, which is the tick's own.
//
// The scripts get Luau's libraries without those that reach outside or
// that differ from run to run: nothing reads a file, the clock or chance.
// One that fails is reported, once for each thing it says, and its object
// does nothing that turn.
//
// The kinds read from a folder: none if it has no scripts.
[[nodiscard]] Kinds scripted_kinds(const std::filesystem::path& folder);

// The types of all that a kind's script is given, as Luau writes them:
// assets/types/sim.luau, which `ersatsz-luaucheck --write` writes.
[[nodiscard]] std::string script_types();

} // namespace sim
