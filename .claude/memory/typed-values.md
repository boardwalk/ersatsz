---
name: typed-values
description: "2026-12-27/28: the user's pass for well-typed values: ids and a few others get real types, units do not; the agreed list, what is done, and what the work taught"
metadata:
  type: project
---

**The user, 2026-12-27:** after sites became objects, "make sure that we're using well-typed values where it makes sense. Things like never storing object IDs in plain integers." And: "I don't want to go too far and give everything a unit."

**Agreed list** ("Let's do your recommended list"), one type per commit:
1. Object id: `sim::ObjectId` is a struct with `value`, done 2026-12-28. A place's id is the same type, so `places::PlaceId` is gone, and so is the wrapper `sim::ObjectRef`: a value holds an `ObjectId` directly.
2. Character id and the player's saved number: `sim::CharacterId`, done 2026-12-28. It converts to `ObjectId` by itself, because a character is an object, but not the other way. Inside the simulation "character" had meant any object with a body, walking objects included, so the simulation's inner workings and `has_character`/`get_character` take an `ObjectId`; only what is for players takes a `CharacterId`. Accounts list their characters with it too. `Welcome` still has both `number` and `character`, which are now the same value.
3. Client and seat: `session::ClientId` and `session::Seat`, done 2026-12-28. In checks, a map of inputs by seat is written `{{{1}, input}}`.
4. Scripts version: `script::Version`, done 2026-12-28, with `get_next()`.
5. Flat rectangles: `world::Area` of two `world::FlatCell`s, done 2026-12-28, for claims, rooms found for places, blocked ground, obstacles of paths and holes in the land. `FlatCell` has `x` and `z` like a cell, so code that only read east and south did not change. This one changed what is saved (a claim has two numbers a corner), so the world's format went to 38. Scripts still give boxes as vectors. Functions that take two cells for an area (`find_in_area(low, high)`) were left.

6. Tick numbers, added by the user on 2026-12-27 after asking for an evaluation: `timing::Tick` in `src/timing/tick_rate.h`. A tick number names a step, whatever the tick rate. `tick + count` gives a tick, and `tick - tick` gives a count. An input's tick is optional now, in place of zero meaning none. Counts of ticks stay plain numbers, but must not stand for time, because the rate can change while counting: the user had the three that did moved to world time the same day (time in the air for animation, how long a lost input is repeated, and the second of notice before a place's ground or new scripts are used). Keep a duration as a world time and compare.

**Not in it** (the user did not pick them): a list of objects as a value (the dungeon keeps who is inside as a string of ids), ids as numbers in interface scripts. Lengths, seconds, seeds, hashes and counts stay plain.

**How to apply:** the style is a struct with `value`, defaulted comparison, and `encode`/`decode` so that it is saved and sent as its number: the ids changed nothing that is saved. Ids test as false when zero, and `id + count` gives an id. The interface's facts keep plain numbers, converted at its edge. Its C++ uses `sim::ObjectId` since 2026-12-30: a second id type of its own (`interface::ObjectId`) was removed when the user questioned it. Other modules may include `sim/ids.h`; never make another type for the same id.

**Learned:** `std::vector<ObjectId>{1}` is one empty id, not the id 1: braces with a number pick the size constructor once the element is no longer a number. Search for that pattern after each such change. `sim.cpp` is exactly at its line ceiling, so check its length after every edit there. clang-tidy wants designated initializers for a plain struct of two numbers, so `FlatCell` has constructors like `Cell`. When a regex turns boxes into areas by the name of a variable, it also catches real 3D boxes: read each hit.
