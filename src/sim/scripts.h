#pragma once

#include "sim/object.h"

#include <filesystem>

namespace sim {

// The kinds that are scripts: every NAME.luau in a folder is the rule of
// the kind NAME. A script gives back a table with either or both of a step
// function, which has a turn for each object of the kind each tick, and a
// used function, which has one when a player's character uses the object:
//
//     return {
//         step = function(self, sim)
//             ...
//         end,
//         used = function(self, sim, who, with)
//             ...
//         end,
//     }
//
// Only an object whose kind has a used function can be used: from where it
// lies, by a character within reach of it, or by the one that holds it.
// `who` is that character, and `with` another object it holds, to use this
// one with, or nil.
//
// `self` is the object whose turn it is, and `sim` is the simulation. Both
// are handles: nothing of the simulation is kept in the script, and every
// read and every change crosses into the simulation itself.
//
// An object's handle is its id. Of any live object near, as the tick began,
//
//     object.kind       its kind's name
//     object.owner      what holds it, or nil of one that lies
//     object.velocity   how fast it is going, in metres a second, a vector
//     object.NAME       what it carries by that name, or nil
//     object.NAME = v   has it carry that
//     self:go(v)        has the script's own object's body go at that
//                       speed, if it has one that moves
//
// and of the simulation,
//
//     sim:near(self, metres)      the live objects within so far that lie,
//                                 and the characters, lowest id first
//     sim:toward(self, other)     how far the other is, each way, a vector
//     sim:held(by)                what an object or a character holds,
//                                 lowest id first
//     sim:messages(self)          what has been said to it since its last
//                                 turn: each a table with `what`, `from`
//                                 and whatever went with it by name
//     sim:send(to, what, with)    says something to another object, with a
//                                 table of what goes with it by name
//     sim:make(kind, where, carrying)
//                                 makes an object, there from the next tick,
//                                 and gives its handle at once
//     sim:give(object, where)     gives an object to another owner
//     sim:destroy(object)         destroys an object, and all it holds
//
// `where` is whose an object is to be: a place, for it to lie there, or an
// object, to hold it. All that a turn asks for is done as the tick ends, or
// none of it is (sim/object.h); but for go, which is the tick's own.
//
// What an object carries, and what goes with a message, is a truth, a
// number, text, a vector in metres, an object's handle or a place. A place
// is a spot in the world that a script is given and hands on, and cannot
// look into: scripts measure from objects, not from the world.
//
// The scripts get Luau's libraries without those that reach outside or
// that differ from run to run: nothing reads a file, the clock or chance.
// One that fails is reported, once for each thing it says, and its object
// does nothing that turn.
//
// The kinds read from a folder: none if it has no scripts.
[[nodiscard]] Kinds scripted_kinds(const std::filesystem::path& folder);

} // namespace sim
