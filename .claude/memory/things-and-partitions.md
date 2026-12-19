---
name: things-and-partitions
description: 2026-12-19 the user's answers on what the simulation holds beyond characters — local things and a few world facts, reach about 100 m, effects land next tick with no special passes, scripted monsters, rules may make and remove things, only what is near a player is stepped
metadata:
  type: project
---

Asked on 2026-12-19 what I needed to split `sim::Simulation`'s partition machinery from the game's rules; the user answered six questions. Not built when written; it is step 4 of the netcode-and-game split ([[game-apart-from-netcode]]), after the message and host split.

1. **Local things and world facts both exist.** "I think we'd have both local and global facts. but I don't know what would be a global fact right now. I'd think everything about keys and doors would be local to a single partition. I suppose an example of a world fact might be time of day or global weather patterns or something like that. but most things would be local." So keys and doors become things at a place in a partition, not the world-wide sets (`taken`, `opened`) they are now.
2. **Reach.** "I think we'll have things like magic users and archers. So you can imagine that maybe 100 meters is a long-range attack."
3. **Effects land on the next tick.** "Yes, I think the next tick is okay. Keys being an exception in a special pass seems like a thing we shouldn't have. If this pass just gets, for example, the effect of a key unlocking a door or something 1 tick earlier, that's very silly."
4. **Things without a player think.** "Yes, definitely. I think a lot of monsters, for example, will be driven by scripts that will look at the state of the simulation and react. That's sort of table stakes."
5. **Rules make and remove things.** "Yes. I think, again, if this takes one tick, for an example a landed arrow to disappear, I don't think anybody's going to notice that."
6. **Only what is near a player is stepped.** "we keep some set of partitions alive when the player is near, and when the player gets farther away, we either stop simulating that partition, or we essentially suspend it entirely and send it back to the store."

And: "I'm assuming things like maximum reach and how far away we step things and how far things can reach could be constants without adding too much complexity."

**How to apply:** the machinery gives each thing what is near it as the tick began (within a constant reach, across partition borders: 100 m is under half a 256 m sector, so a partition needs its own things and its neighbours'), delivers what one thing does to another as messages taken on the next tick with ties by lowest id, lets rules make and remove things with ids given deterministically, and steps only partitions within a constant distance of a player. No pass before the tick for any one kind of thing. Scripts for monsters read nearby state as the tick began. See [[sim-architecture]] (next-tick messages were agreed 2026-12-11) and [[world-is-the-world]].
