---
name: stacked-dungeons
description: "2026-12-25: a kind of dungeon with rooms around a chasm, walkways and an endless pit; built, played and removed the same day, last in commit 33ab073; the user's rules, what playing it showed, and their thoughts on why good dungeons are hard to make by rule; dungeon design is tabled"
metadata:
  type: project
---

Agreed with the user on 2026-12-25, after the measures and pictures ([[measuring-dungeons]]). docs/stacked-dungeons.md has what it was. **Removed the same day** with the user's agreement (see the end); the text below is from while it was there.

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

**Tabled by the user (2026-12-25):** "It's exhausting and I need to think about it." Do not bring dungeon design up again unasked. They played chasm 3 with the new goals: "it's not like I had to be strategic"; several keys "just means I had to kill more stuff" and "I just kept running around until I ran into the last key that I needed". My reading, which they have not agreed to: a player has to know something before choosing (see the key or the door first), and the choices must differ and not all be needed. My proposal, not answered: one chasm by hand with three keys in view from the entrance and a door that needs any two.

**Removed 2026-12-25,** agreed by the user after I listed what was not hooked up: the chasm generator, the one made by hand, the pit, doors with several keys, pits in the measuring tool, and the host's replacing and removing of sites (see [[placements]]). Commit `33ab073` is the last with all of it. Baddies still stop at edges, and still carry keys in the small dungeons and crypts.

**The user while agreeing:** "I do like the chasm variant, but I don't think we figured out how to bring it all together yet." Perhaps it is their "bias toward minimalism", and interesting dungeons need "a lot of different components that go into them and a lot of code to mix everything together". "It seems like there must be a set of rules that encode precisely what makes a good dungeon", but that may be like "writing self-driving car software in pure C++ with no AI model": years of brain and cultural evolution in a few rules, "which may simply be impossible".
