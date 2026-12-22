---
name: map-view
description: 2026-12-21 dungeon map view agreed as a diorama; plan and order in docs/map-view.md; the user's steers; open questions on keeping and uncovering
metadata:
  type: project
---

Agreed 2026-12-21; the plan, with its order, is `docs/map-view.md`.

The user's steers:
- A diorama, for orientation in larger, more complicated dungeons.
- Only the view for now; no map or compass, nothing marked. Maybe later.
- Show the rooms you've been in plus a little ahead, as bzr's Guide uncovered a cell or two past what was walked (bzr `data/scripts/guide.lua`, `see`: cells reachable through doors within 30 m).
- Toggling must be quick and easy, and snap with no transition.
- A landscape overhead view comes later as a separate feature. The game bzr enhanced just moved the camera far away looking down, with no special drawing. It should look like the dungeon diorama when it comes.
- They took my recommendations: a key toggles a full-screen mode; the world goes on and the character stands still; orbit and zoom around the character from a steep angle; all uncovered floors shown; world colours to begin with.

Why the map is built from places (`world::Space` air boxes), not by hiding world pieces: the dungeon rock is the envelope minus every hollow, cut into boxes spanning many rooms (`Carver::rock` in `src/dungeon/made.cpp`).

Open when written: where uncovered state is kept (I recommend server-side with the character), and whether uncovering goes by distance along the way or by adjacency.

Related: [[gpu-scene]], [[seeing-into-spaces]], [[camera-rework]].
