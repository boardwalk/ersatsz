---
name: labels-over-objects
description: "2026-12-29: the interface reads objects directly and shares scripts with the kinds; the engine gives only generic access, never a function per feature; labels over characters and baddies, after bzr's"
metadata:
  type: feedback
---

I first proposed a `get_label` function for kinds, carried to the interface by C++. The user: "Why can't interface scripts look into the simulation? This seems like a dark road to having many functions like this talking between the two sides." And then: "we're not trying to separate the game scripts like kind scripts from the interface. I expect them to work together. It's just that the engine should be mostly ignorant of the game." They called `get_objects_in_view` "pretty generic", which is the measure.

**Why:** each function that only passes something from one script to another through C++ makes the engine know one more thing about the game.

**How to apply:** when the interface needs something from the game, let its scripts read objects (`host.get_object`, `object.health`) and require `@game/kinds/shared/...`. Add to C++ only what a script cannot know, such as where something is on the screen, and name it for that and not for the feature.

The labels (`assets/interface/labels.luau`) follow bzr's (`runtime/portable/context.cpp`, `kLay...`): a dark panel, a stripe at the left, sizes in heights of a capital letter. The user wants the stripe to say more later, such as hostile, easy enemy, or something to pick up; what exactly is open. They replaced the health bar at the bottom. See [[engine-and-game]], [[interface-toolkit]], [[luau-typing]].
