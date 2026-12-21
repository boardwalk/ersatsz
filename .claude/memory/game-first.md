---
name: game-first
description: "2026-12-14 the user's worry that the project is going scenery first over game first, and what they say it is trying to build"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-17T03:56:08.588Z
---

On 2026-12-14, after the cliffs, collision and overhang work, the user stepped back. Their words:

- What it is for: "an interesting setting for a game. So memorable and interesting to look at. And usable enough to be a setting for gameplay."
- Realism: "this is not really meant to be realistic, just realistic enough so that in a local view it's plausible."
- The worry: "I have a sneaking suspicion we're sort of going scene first over game first"; "I can't shake the sense that we should be doing game first over scenery first. Or at least making a very concerted effort to join these two parts, the game and the scenery, which is not something that the game is going to do by itself."
- On what is generated now: "not much more than a bare planet"; "it is harder to imagine plains and cliffs and riverbeds as really that interesting to be in."
- What they still want: "a very large world that is persistent in the sense that if you visit the same place, you will see the same thing and you get to know these places."
- Caves, arches, underground water: "I think we had essentially decided that these things ... would be placed after the fact, procedurally. Or hand-placed in some cases."
- Their open question: "Do we keep layering on top, or do we add more to the generation?"

**Why:** the terrain work ran well ahead of the game; the user started the project needing "a world to put stuff in", and the world was meant to serve that.

**How to apply:** before proposing more terrain or rendering polish, say what it does for play, and prefer work that joins game and land (places at the character's scale, entrances, landmarks) over work that only improves the view. My own reading, given to the user and not yet answered when written: the land has nothing at the scale of the character's moves (walls are 5 to 180 m, valleys 32 m and up), and the next step should be one playable place built into the land, then let that say what the generator and placement must supply. See [[design-direction]], [[terrain-generation]], [[discuss-before-reworking]].

**Later the same day, the user agreed** ("I think we're in agreement. we have a tremendous imbalance in scales here") and added what the intention has always been: the world is large; travel is a mix of going overland towards a landmark or battling across the landscape, and "hopscotching across with some sort of controlled fast travel mechanism", "where we want you to go", though "you could always hoof it". "One of the wow factors I sort of came into this project trying to go for is scale and awe in terms of size and breadth. And so I don't quite want to make the world smaller." The mood: "the essential vibe of the world is going to be a lonely one. But there's a difference between nothingness and desolation." They asked for "a questionnaire of sorts I can fill in", to go back and forth on, in `docs/world-scale-and-travel.md`: written there 2026-12-14 (sections A to H, with numbers from the code and my starting guesses marked as mine). Their answers, as they come, belong in that document, not here.


**One scene, 2026-12-15 (the user's words):** "We have kept building these separate scenes over time. And to some extent, that's interesting for testing, but really this is supposed to be one scene, which is the game. ... hopefully we'll have enough of those other scenes that we can just fold them all into the game as a singular thing." So new game work goes into the world scene (`--scene world`), tested there; the other scenes are for tests until folded in. **2026-12-16:** `world` made the default scene, after a replay played the wrong scene; the user: "I'd consider all the other ones fragments of debugging at this point. We don't have to remove them immediately, but we probably will eventually." The first slice was built the same day: a site near the world's start with a tower, a cutting down through a hole in the land's surface, and a made dungeon under the ground (`src/places/site.h`).

**Land out of the game's way, 2026-12-15 (the user, interrupting my work on sites the bot could not reach):** "We haven't done any testing on how passable any of this terrain is and how workable any of it is for gameplay ... I'd rather flatten the land entirely for now than spend any time like this on it ... we should be building the terrain we want for the gameplay. Not building the terrain and fudging our gameplay onto it." Model: Nintendo prototyping Breath of the Wild's systems in a simpler game first, but staying 3D. Take the land out of the difficulty: "either pure travel time or including some cost in terms of speed to pretend there were monsters on the way". **How to apply:** do not spend time making placement, ways on foot or bots cope with the map's land (cliffs, mesas, beds); when game work hits a land problem, stop and take it to the user. I proposed a flat world scene behind a switch, legs measured as distance over running speed times a slowdown, the land shaped around the game later; the user had not answered which when written.
