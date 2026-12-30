---
name: labels-over-objects
description: "2026-12-29: the interface reads objects directly and shares scripts with the kinds; the engine gives only generic access, never a function per feature; labels over characters and baddies, after bzr's"
metadata:
  type: feedback
---

I first proposed a `get_label` function for kinds, carried to the interface by C++. The user: "Why can't interface scripts look into the simulation? This seems like a dark road to having many functions like this talking between the two sides." And then: "we're not trying to separate the game scripts like kind scripts from the interface. I expect them to work together. It's just that the engine should be mostly ignorant of the game." They called `get_objects_in_view` "pretty generic", which is the measure.

**Why:** each function that only passes something from one script to another through C++ makes the engine know one more thing about the game.

**How to apply:** when the interface needs something from the game, let its scripts read objects (`host.get_object`, `object.health`) and require `@game/kinds/shared/...`. Add to C++ only what a script cannot know, such as where something is on the screen, and name it for that and not for the feature.

2026-12-30: the user found `get_character_feet` and its neighbours in `sim.h` too much game in the engine. `usable` and `falls` are now read only by scripts and checks. The highlight became `host.add_style(object, { tint = color })`, with `highlights.luau` choosing what and how bright. A style is per viewer and per frame; what everyone should see belongs in the look of the object. The user wants room for other styles of a single object later (glow, outline, desaturation, bloom), not built yet. The interface runs before the scene is built, so what it asks for shows in the same frame. In `sim::Simulation`, "body" means any object with a body, and "character" a player's.

2026-12-30, split screen: the user asked for each player's interface to be theirs, and the menus everybody's. `main.luau` runs once for the window and `player.luau` once for each player, each in a Lua state of its own (`client::Interfaces`), agreed because per-player tables in one state would be easy to get wrong. A panel of a player goes in `player.luau` and is written for one player; it never names the character. The two kinds cannot reach each other: nothing has needed it.

The labels (`assets/interface/labels.luau`) follow bzr's (`runtime/portable/context.cpp`, `kLay...`): a dark panel, a stripe at the left, sizes in heights of a capital letter. The user wants the stripe to say more later, such as hostile, easy enemy, or something to pick up; what exactly is open. They replaced the health bar at the bottom. See [[engine-and-game]], [[interface-toolkit]], [[luau-typing]].
