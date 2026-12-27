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
