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

Why the map is built from places (`world::Space` air boxes), not by hiding world pieces: the dungeon rock is the envelope minus every hollow, cut into boxes spanning many rooms (`Carver::rock` in `src/dungeon/generator.cpp`).

Decided 2026-12-21: what is uncovered is kept by the client for its run only ("we're still very early in the design process"; may change); uncovered = the place you're in plus the places that open onto it, whole.

Related: [[gpu-scene]], [[seeing-into-spaces]], [[camera-rework]].

Built 2026-12-21: step 1 (21e12ec, `client::MapCamera`, M / d-pad up, settings camera_map) and step 2 (b4ec6ce, `view::make_place_meshes` per roofed place, a third view bit per seat, `Look::mapped` so replays show it, `--open-map`, check picture `map`). Step 3, uncovering (the place the character is in plus the places that open onto it, kept by the client while it runs), was put off by the user on 2026-12-21: the map stays as step 2 left it, every place shown. Portals not on the map is expected (nothing marked). Place meshes are in the order of the level's roofed spaces (base level first, then each site as `relevel` adds them), so a space index maps to its place mesh.
