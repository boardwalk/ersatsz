---
name: stacked-dungeons
description: "2026-12-25: the new kind of dungeon, rooms around a chasm with walkways and an endless pit; the user's rules (jumps on the main way in under 40%, falling kills, baddies stop at edges but may be pushed later); one made by hand, played and liked; then the generator (kind `chasm`), built and to be played"
metadata:
  type: project
---

Agreed with the user on 2026-12-25, after the measures and pictures ([[measuring-dungeons]]). The plan and what is built are in docs/stacked-dungeons.md.

**The user asked for** "things like walkways and real endless pits, and more circumstances where you can tell it's a 3D space and the rooms stack and connect."

**Their changes to my plan:**
- My rule that the main way never needs a jump over a pit was "a little strong": "We can let it happen, it just shouldn't be an every time thing", "probably less than 40%".
- Falling into the pit: "you should just die", back to the spawn point. I had proposed a quarter of the health. "We'll have to tune the difficulty here, but I don't imagine it'll be hard even with them."
- Baddies not walking off is fine, but an ability that pushes them in is "not off the table". So the pit kills baddies too.

**Step 1:** one dungeon made by hand, kind `stacked`, `--scene made:stacked`. My additions: a bind point in the first room, since a fall sends the player back there, and storeys of 6 m.

**They played it (2026-12-25):** the camera "feels fine", "the verticality here is great. It feels much more like a space than a set of connected rooms". Few places to shoot from safety, but at least one. They asked if a generator could make such things. My answer, which they agreed to: yes, if it starts from the chasm; the risk is sameness, so the chasm's shape has to vary; the one made by hand stays as the yardstick.

**Step 2:** the generator, kind `chasm` (`--scene made:chasm:3`), built the same day, to be played.

**They played the generated ones (2026-12-25):**
- They all feel like chasm dungeons, "a specific chasm flavor", so not a replacement for the other generators. The lower levels are sometimes a little interesting.
- All have the same goal: "find the red key, go through the red door, exit. I'll instantly go straight to trying to do that rather than do anything else."
- "We're going to have to keep doing this, meaning coming up with ways to generate dungeons, and basically learn and smush them all together in one", or "maybe not quite", with themes or flavors. So a new kind sits beside the others, it does not replace them.
- They saw a baddie fall into the pit once. Rare, "we may not necessarily need to fix it".

Known weak point: few baddies can be shot safely (about a quarter, hoped for half).

**Agreed after that:** no single generator for everything. Different kinds are to be joined in one dungeon, "in a way that isn't jarring but gives variety". Goals are a part of their own, to "add on to over time and mix and match". The first two I proposed: a baddie that has the key, and several locks on the last door with keys in any order. Both built the same day, and to be played: `assets/dungeon/goals.luau` chooses, `locks.luau` adds them to any kind of dungeon; the chasm uses both, the small dungeons and crypts only the baddie. A `lock` now makes only the door, and a `key_place` makes the key. The falling baddies were a real bug (rounding in the edge test, and sliding along a wall), fixed since a carrier can fall too. See [[measuring-dungeons]] for what limits all this: the user's stamina for playing them.
