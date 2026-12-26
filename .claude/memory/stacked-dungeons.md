---
name: stacked-dungeons
description: "2026-12-25: the new kind of dungeon, rooms around a chasm with walkways and an endless pit; the user's rules (jumps on the main way in under 40%, falling kills, baddies stop at edges but may be pushed later); step 1, one made by hand, built and to be played"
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

**Next:** the user plays it. If the feel and the camera are right, the generator (step 2), and the measures that this kind needs.
