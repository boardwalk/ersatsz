---
name: next-directions
description: Four directions the user laid out on 2026-12-11 for what follows the first dungeon (level files and an editing mode, procedural generation, enclosing dungeons with cutaway visibility, world data layout), with their stated views on each; floated, not decided
metadata:
  type: project
---

On 2026-12-11, after the piece-based dungeon was committed, the user listed four directions and asked where to start. They said they were "not sure which one is most valuable". None was decided in that message.

**What the user said about each**
- Levels in files, and editing tools: "almost certainly what we're going to do eventually". They prefer an editing mode inside the engine to a separate GUI tool that would have to render faithfully all over again; making the renderer a library was mentioned as the alternative.
- Procedural generation: "a fairly deep one", because they want both the generation and the dungeons to be good.
- Enclosing the dungeon so it is "more like an actual dungeon": dungeons are traditionally underground. They expect to take inspiration from games with cutaway views, and named Donkey Kong Bananza as one that keeps orientation and visibility in deep spaces.
- World data layout: probably a top-level topography map, possibly from weathering simulation plus hand tweaking; hand-authored content layered on top; procedurally generated content, with one-off fixes in certain cases; and a balance between generating ahead of time and on demand, since generating everything would be an enormous amount of data.

**What I recommended (mine, not confirmed):** enclosure first, as a small experiment on the existing dungeon, because how an enclosed space is seen decides the pieces, the camera and what a good room is; then level files and the editing mode, which reuses the cutaway; procedural generation after there is something to do in a room; world data layout grown alongside, starting with a single interface that hands out pieces for a region.

**Chosen 2026-12-11:** the user agreed with enclosure first ("I agree with the enclosed dungeon direction"). What they asked for and what I built is in [[seeing-into-spaces]]. The order of the other three is still open.

**2026-12-12, after the enclosed dungeon was committed (f7e2aae):** the user played it with keyboard and gamepad ("it all seems to work fine"), is not concerned about the ramp's cut face hiding the character from under the ground, and considers the point proven "that this camera viewpoint can work". They asked what I think should come next and leaned towards extreme render distance, "just to get that out of the way": the goal is "to see as absolutely far as the eye can see"; their other project reached about 20 km and "that took a lot of work retrofitting the old renderer". They expect it to need an LOD system and to raise how far out data is pre-generated, which "may itself tie into the LOD system". No useful landscape or content is needed yet, but "the actual pixels should come from shapes we control". Not yet decided when I wrote this; check the conversation for their answer.

**How to apply:** for the remaining three, check which the user picks before starting; do not treat my ordering as theirs. See [[design-direction]] and [[world-coordinates]].
