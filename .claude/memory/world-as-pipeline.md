---
name: world-as-pipeline
description: "2026-12-14 the user's direction that the world is the output of a pipeline that is re-run as rules and content are added, never a map set in stone; places of interest first, land around them; not samey"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-15T01:21:56.827Z
---

On 2026-12-14, after filling in the questionnaire in `world-scale-and-travel.md`, the user set out how they want the world made. Their words:

- "our world generation has to be game first, not geography. We're essentially doing this entire thing exactly backwards."
- Next thing to think about: "density and placement of things like POIs and landmarks ... if we had a list of types of POIs, and the density we want to target, then we can start thinking about how to place those in an interesting way and build the geometry of the world around that."
- Sameness: "One thing that I am quite sensitive to is not having this push us towards filling the world with samey bits of content ... open world games from publishers like Ubisoft were famous for. And so making these bits of content meaningfully different. Will be, I think, the name of the game."
- No fixed map: "something quite not good to do would be to try and build a map in a, 'oh, this is the map fashion.' ... as we add more bits of hand authored content and non-hand authored content, we can regenerate the whole world, and any rules that we add are taken into account, and everything fits together like a jigsaw."
- "we build the pipeline to build the game, and then we keep adding to that pipeline." Reference point: Dwarf Fortress, which "kept growing over time ... I don't think that would work if we set a map in stone."
- They asked for critique, not agreement: "please don't just say that's a great idea. I want critiques too."

**Why:** the land ran ahead of the game (see [[game-first]]); the user does not want to commit to a seed (see [[terrain-generation]]: "it's totally fine if the world changes. we'll just reroll").

**How to apply:** nothing placed in the world may depend on a fixed seed or on fixed coordinates; content is placed by what it needs of a site, not by where it is. Do not propose hand-editing a particular generated map. When proposing content kinds, say how each differs in what the player does, not only in how it looks. Critiques I gave the same day (mine, not yet answered when written): placing by rule needs deliberate stability or every added rule moves everything; persistence and saved games force a freeze or pinning some day; a list of kinds with target densities is itself the samey pattern unless how a place reads from afar is kept apart from what happens there; the number of distinct places is set by authoring time, so world-wide density is an output; and one played place should come before the machinery (the user's own H1 answer: a landmark in view, a dungeon, a portal back, at the present start). Two answers in the document disagreed when written (B2 against B3 on portals); the user settled it the same day, below.

**Later on 2026-12-14, the user's next step and clarifications:**

- A "director's map" built on top of the world map "that will guide the player along", holding "portals and quests and settlements that you should see in some rough sequence, though there well may be branching paths". On that path something worth stopping for comes every couple of minutes; off it, "you may not see anything interesting for literally days of real time", only wild monsters.
- Portals: most work only after the exit has been reached on foot; "unrestricted portals that do not require you to reach the exit on foot ... will exist but be uncommon", for things like reaching a new continent.
- The next step they see: "the very beginnings of this game map generation": find the player's start, place the playable regions, route the player between them with dungeons scaled for the player, settlements to return to, and portal entrances and exits, restricted or not. "you'd essentially be generating a graph that represents the player's path through the game", by deterministic randomness under rules and heuristics.
- "Ruggedness" as difficulty was not meant as the literal value: it is terrain with climate and kind of country together (a volcanic region as the hardest part, "just an example, not to be taken literally").
- The haze distance "is something easily changed and not really something that matters right now".

The user then made plain what the generation is for: "this generation is primarily an authorship tool. I am basically addicted to automation, and the idea that I can reroute the entire game when I see something wrong is very enticing." Whether it can also grow the game after release "is an open question of whether we can make the whole thing stable or not"; the tool is worth having either way, the fallbacks being content added by hand or freezing at the level of the game's path. They took the point that the script need not be random for a persistent world. They asked what solver would suit hard and soft constraints with optimisation; I suggested plain code computing candidate sites and tables, with OR-Tools CP-SAT choosing among them (clingo if the script itself comes to be generated), not yet decided.

Then the user pulled back from sequencing the whole game ("I'm getting a little bit ahead of myself because I don't know why we would need to sequence the whole game when we don't have a single usable dungeon yet") and turned to dungeons: "I think we should start thinking about how to generate dungeons. And I don't want them to be mediocre." They expect "a mishmash of whatever works": generated and authored pieces, authored and generated chunks, with hard and soft rules particular to dungeons (line of sight to the next room; only gaps that can be jumped). So dungeon generation comes before the game's path.

My suggestion in reply (mine, unanswered when written): keep three things apart, the script (the graph of what the player goes through, small enough to write by hand as data), the placing (which real site each node gets, by search, re-run freely) and the filling (what makes up each cluster, from a catalogue by rule); and start with a script of three or four nodes at the present start. See [[world-storage-direction]], [[discuss-before-reworking]].

**2026-12-15, after dungeons were made from room pieces in an envelope, what the user sees next:** "we just need a lot more pieces. and a planner to make it feel as if it was built with a goal in mind." And joining the two halves: "I could also see joining dungeon generation with scenery above ground and generating that ... scenery could have some sort of meta goal as well ... Or at least letting underground things and above ground things interact in some way. So it's not like you're in one mode and in another mode when playing the game. That was a deficiency of the inspiration for this game, which was that you were either on the landscape or in a dungeon, and never the two shall meet. And I think some of the more interesting interactions in a game like Elden Ring or Breath of the Wild is where you're exploring ruins and you find a dungeon and whatnot. And I don't think a planner is ill-suited for seeding the creation of something like that." So: one planner for what is above ground and below, ruins that lead into dungeons, no hard line between land and dungeon.
