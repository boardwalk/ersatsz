---
name: sites-as-objects
description: "2026-12-27: agreed with the user: a site is to become an object like a portal did, designed after live scripts step 3 and before step 4; ranges for acting, ground and being seen; the planner as the first script of the world tier"
metadata:
  type: project
---

**The user, 2026-12-27:** "in a perfect world, everything would just be an object doing work and creating and sending messages to other objects, giving those objects the facilities they need rather than having specific C++ encoded roles". They asked whether the planner and the dungeon generator should be one thing, and pointed to portals becoming objects ([[portals]]).

**Agreed (my answers, "yes"):**
- The seam between them stays: the planner decides, with what only the host knows; the generator works out the same dungeon everywhere from a small record. `places::Site` between them is too specific: it has its own storage, kinds and five messages, beside the `site` object, and the tower and the cutting are game design in C++ (`src/places/site.cpp`).
- **A site becomes an object of an ordinary kind** (such as a crypt), with a seed among its values. Its script has turns, and a function that returns the ground and objects it brings. The planner makes such objects.
- **Three things the engine needs:** work longer than a tick (it depends only on values fixed when it starts, and takes effect at an agreed tick, where everyone waits who is not ready); objects that bring ground; scripts for the whole world, which only the host runs, with the planner as the first. No open-ended background work inside the simulation.
- **Three ranges:** acting (turns and messages) keeps the fixed reach; ground goes by the columns it covers; being seen goes by size, about 50 times the height (the tower of 42 m gives the 2 km chosen before), so that nothing is baked in.
- **Ground and looks come only from fixed values** (kind, place, seed), never from what the object is doing, so they are the same while it is asleep or not on a client. Changing those values is an explicit switch at a tick.
- **For huge things, only when something needs them:** a coarser grid to find them by, like the rings of the land; and objects that bring other objects, whose simple outside is seen from afar and whose parts take over up close (one dungeon is about 100 MB of mesh, its outside 5 MB). The user: "I wouldn't necessarily expect to be placing a site that is the size of a mountain. But it might not be impossible."

**How to apply:** design it with the user after step 3 of [[live-scripts]]. Step 4 there, switching dungeons live, should then mostly follow from it, so do not build special code for sites first. See [[placements]], [[game-planner]], [[things-and-partitions]].

**The design, agreed 2026-12-27:** an object of the one kind `dungeon` (the user's name for it: "everybody knows what that is"), with `get_outside` (cheap, seen from afar) and `get_inside` (slow, in the background) in its script. The object comes first, its ground about a second later at a tick the host picks. An object with ground never moves, and its ground goes with it. The host keeps a list by the columns covered, a copy saved with the object. Clients get the same short record and make each dungeon once. The object has `decays_at` forever.
- **Only the seed is saved, not the shape of the way down** (user): it is worked out from the land each time.
- **Space is first come, first served** (user): "the first object that gets created claims that volume in space". So the claimed box is saved too, and scripts must stay inside it, or a changed script could make two overlap.
- **Whoever is inside a dungeon that changes goes back to its entrance** (user): "the simplest robust option", because being in bounds could still mean behind a locked door, and a bind point may be gone.
- **The planner stays as it is** and only makes objects instead; a general script for the whole world waits until there is a second one.
- **Both plans stay** (user, 2026-12-27): the value `plan` is `crypt` or `random`, and the planner keeps its rule.
- **The attempt is not saved:** making a crypt from its seed alone takes 7 ms at the median and 50 at most.
- **Steps:** (1) make each dungeon once on a client, built; (2) the saved site becomes an object, its id in place of the number, built 2026-12-27: the host makes the object itself, like a character, and marks the columns bare so that the objects inside come by the usual way; (3) tower, way down and choice of spots into scripts; (4) reload dungeon scripts live.
- **Agreed 2026-12-27, after step 2:** the word "site" goes away. The engine says "place" (`src/places` already does), the game says "dungeon". The rename is done (2026-12-27): `places::Place` is a made place, `PlaceId` the object's id, `Placement` what is saved, and `places::Fit` (envelope, way down, tower) is what step 3 replaces. Files: `src/places/fit.*`, `src/game/host_places.cpp`, `place_maker.*`, `src/client/shown_places.*`. The small game's kind is `tower`. World format 34. Say "position" for where an object is.
- **The values `exit`, `inside_from` and `inside_size`** on the object are only there until step 3: the host writes them because the script cannot work them out yet.
- **Step 3 built 2026-12-27:** a kind brings ground if its script has `plans`, `get_claim(plan)`, `get_outside(place, land)` and `get_inside(place, outside)` (type `Ground` in `assets/types/dungeon.luau`). The tower and the way down are in `assets/dungeon/outside.luau`; `src/places/fit.*` and the cutting in `src/dungeon` are gone. Positions are in cells from the object, which lies on the ground at the corner of its claim. `get_outside` also returns values for the object (`exit`, `inside_from`, `inside_size`), set only when it is made, and objects such as the bind point. The planner calls `world:find(kind, plans, ...)` and `world:place(spot)`. `--scene made:PLAN:SEED` puts one on a level field. Checked against the old C++: the same saved world and picture on flat land, and the same pieces for 1,152 places on each of three hilly lands. World format 35.
- **Not done:** how far a place is seen is still a fixed 2 km, not 50 times its height (rule 6). Not asked of the user yet.
- **Offered, not decided:** scripts of kinds call a position a `Place` (`sim:get_place`), which now clashes with the engine's word. Renaming it to `Position` is a mechanical change.
- **Queued by the user for after step 3:** a pass for well-typed values where it makes sense, for example never an object's id in a plain integer.
