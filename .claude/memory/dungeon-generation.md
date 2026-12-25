---
name: dungeon-generation
description: "2026-12-25: dungeons are to be more interesting; their generation is in Luau (assets/dungeon), made in the background on request, only the seed and the attempt that worked are saved; everything placed comes back by itself, drops decay, chests; all built; next are layouts and rooms with the user"
metadata:
  type: project
---

**The user, 2026-12-25:** dungeons are "not that interesting": few room designs, dull rooms, dull connections, and no reason to go in rather than fight baddies on the land. "There needs to be something extra waiting for you or drawing you to travel through the dungeon": a chest with more coins than a baddie, "maybe baddies drop 1 coin and chests drop 20 or something". They proposed generation in Luau, to keep game code out of C++ and because rules about rooms fit a script. This replaces their choice of C++ on 2026-12-14 ([[design-direction]]).

**Decided by them the same day:**
- Generation does not run on the main thread: "you make a request for a dungeon of particular specs, and the response comes back later. not within a single tick."
- The result is not saved: "resist saving the result of dungeon generation for a bit longer". I had proposed that the host saves and sends it. Only the seed and the number of the attempt that worked are kept.
- Fixing the retries or moving first, either order.

**Built first, in C++ (how it works is in docs/dungeons.md):** 98% of first plans fit (was 85%), 73% on the first attempt (was 32%). Rooms used to be put down without taking any back, and loops were connected last, so plans with loops and drops mostly failed (31% fit). The check that mattered: after each room, every room must still have enough free doorways. Trying more placements for each attempt only made it slower, and placing rooms of loops first hardly helped. World format 22.

**Still true, for the talk about layouts:** plans are small by their own rules, not because they fail to fit: 6.9 rooms of the 12 allowed, 0.3 loops and 1.4 locks each (2,000 seeds).

**Moved to Luau the same day, with the same rules** (docs/dungeons.md has how, and when a dungeon is made). Compared with the C++ version: about 23,000 dungeons over six envelope sizes, none different. Slower: median 0.6 ms, 99% about 25 ms, worst about 80 ms in the usual size (C++: 0.1, 2.7, 5 ms), fine in the background. The user agreed to the timing beforehand: a new dungeon comes a moment after it is chosen, clients are told of it early, and the game waits if one is missing, as going on would let players fall through floors. Checks: `ersatsz-dungeoncheck`, with the rules of plans and rooms tested in Luau (`checks/dungeon/*.luau`). World format still 22.

**Everything comes back, agreed with the user 2026-12-25, before the chest.** Asked how chests refill, they answered that "every One should be reusable": no dungeon is a one-time one, unless a use for that is found. The rules are for the whole world, not for dungeons:
- What the world places comes back by itself, also with players near. Whoever is near stops the forgetting, and the design has to live with that ("we need to make the design of the game work within that constraint").
- Nothing is taken from players: they keep keys. No moving people out, no keys that cannot leave.
- What a player drops decays, 10 minutes by default.
- Cleaning up is the default and saving is opt-in ("err on the side of cleaning up our garbage unless we opt in"), one value `decays_at`: not set, forgotten once nobody has been near for 10 minutes of world time and made again from the seed; a time, gone then; never, always saved. The simulation sets it when an object is put down and clears it when it is picked up; a kind says how long with `get_decay_time`. Forgetting is by column and knows nothing about dungeons; sites and dungeon parameters stay in their own records. A partition's own values are the opt-in for facts without an object.

**Step 1 built 2026-12-25, keys and doors** (docs/simulation.md): a `lock` object looks after both. The key knows its door, not the other way round. A door opens from its far side without a key, the user's condition for letting it come back at any time. No extra rule for plans was needed: one that nobody can get stuck in, whichever keys they leave behind, is also fine when every door locks again (85,000 solvable random plans, none different). A value named `box` makes any object solid, so the lock calls it `door_size`. World format 23.

**Step 2 built the same day, dropped items decay** (`decays_at` and `get_decay_time`, docs/simulation.md, Objects). "Never" is `math.huge`. A baddie's body uses the same value instead of its own timer. Outside a saved world, a leaving player's keys used to be put back by the host; removed, as locks bring them back. No kind of the game has a `get_decay_time` yet. World format 24.

**Step 3 built the same day, forgetting columns** (docs/saved-world.md, Forgetting). The host sends a site's objects again to a column that is "bare" (new or forgotten) when a player comes near. Found while building: columns are forgotten one by one, so a maker (lock, spawner) can be new while its old key or baddie lies in the next column; what they make knows its maker and goes with it (`shared/made.luau`). World format 25.

**Step 4 built the same day, the chest** (docs/simulation.md): 20 coins straight into the pile, baddies down to 1, one beside the exit and one in each dead end without a key, full again after 10 minutes. The places were my proposal. In 64 dungeons: 1.5 chests each on average, and 38 have only the one at the exit, because few dead ends are without a key.

**Next:** layouts and rooms, to be talked through with the user first.

See [[game-planner]], [[placements]], [[work-out-of-frames]].
