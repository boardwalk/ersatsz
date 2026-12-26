---
name: reasons-for-dungeons
description: "2026-12-25: the user wants each dungeon to have a reason why the place exists, threaded into its generation, before more work on layouts and rooms; about 10 minutes for perfect play; agreed shape: origin, event, present use; first one a crypt, robbed, now a bandit hideout; plan in docs/dungeon-reasons.md"
metadata:
  type: project
---

docs/dungeon-reasons.md was cut down to what is built and decided on 2026-12-25; `33ab073` has the full plan.

**On hold since later on 2026-12-25:** the user turned the story down, see [[measuring-dungeons]]. The sizes below still hold.

**The user, 2026-12-25,** after my three steps for dungeons (bigger layouts, rooms with a purpose, seeing ahead: "pretty much the right ones", but "we need to zoom out"):
- **Length:** about 10 minutes for someone playing perfectly, 2 to 3 times that for a person. Now "in and out of a dungeon in a minute or two".
- **Reason:** "the reason why the place exists, not why we're here", and not that it has loot. Made by people or by nature, "as contrived and gamey as we want, but the player should be able to understand it". It should influence which rooms there are and how they are placed relative to each other (they named Blue Prince; "we won't be that intricate to start").
- Their examples: a natural cave, a prison, a hive of monsters, a crypt or tomb, a shrine. Homes for people wait until settlements are clearer.
- Mixes and weightings are possible, but not so mixed that people do not recognise a place.
- Gameplay and dungeon design go together: gameplay is hard to improve "without more situations to put the player in".
- A generated history of the world (peoples and geology), offline and shipped like the map, is an idea they are unsure about now: they cannot yet see the interface between history and play. Placed sites shaping the land is still planned.
- "we have to figure that out before moving on": no building before the shape of a reason is agreed.

**Measured 2026-12-25 (64 dungeons):** the walk through every passage is 354 m on average (144 to 720), 59 s at a run; 6.9 rooms, 8.5 spawners. So 10 minutes is ten times today's, and cannot come from room count alone.

**Agreed by the user, later the same day:** a reason is three facts: what it was made for, what has happened to it since, and what it is used as now ("a lot of history is repurposing of existing spaces"; this replaced my "who is there now"). A couple of options for each, added to over time. The first is theirs: "a crypt that was robbed and is now a hideout for bandits".

**My plan for it is in docs/dungeon-reasons.md** (mine, not yet agreed when written): the origin makes the plan, the event changes it, the use takes over rooms by what they are like and not by name; bandits above, the dead below; four sections, 25 rooms.

**The user on the plan, later the same day:** "yes, you can get started on the layout"; "I want to bite off a reasonable amount". Sizes: 10 minutes "might be the median", small ones as small as today's average, large ones "An hour, maybe", with a good distribution, and "a signpost for the larger ones". Two kinds of enemy: yes if the second can be made to play differently from today's baddie, "or at least play with the idea". They asked whether it is routed by hand first and then taught to the randomizer, and how much randomness keeps its identity ("a point to tune"). I said: plan by hand, layout random from the start; rules for the plan once it plays well.

**Built 2026-12-25, the layout of the crypt** (docs/dungeons.md, `assets/dungeon/crypt.luau`): 25 rooms in 6 x 12 x 6 columns and floors; fits every time (80 seeds, 7 attempts on average, about 10 ms); the bot takes 4.5 minutes through every passage, against 75 s for a small dungeon; about 35 spawners. A site has a `kind`; the planner makes sure of one crypt within 800 m and otherwise places small dungeons. `--scene made:crypt:SEED` plays one by itself. The user played one: "it worked out pretty well". They asked for a new kind to need no C++: kinds are listed in `assets/dungeon/kinds.luau` with their size and plan, C++ only passes names. The outside (tower, cutting) is still C++ and the same for all. World format 26.

See [[dungeon-generation]], [[world-as-pipeline]], [[game-planner]], [[content-is-offered]].
