---
name: camera-rework
description: 2026-12-16: the camera is being rebuilt from bzr's world rig with live settings; decisions, order, and progress (step 1, settings, built)
metadata:
  type: project
---

The plan, with all 28 keep-or-drop points, the defaults and the order, is `camera.md` at the repo root. Source: [[bzr-camera-source]]. It comes before portal step 3 ([[portals]]), which needs a camera that can line up through a doorway.

The user's decisions on 2026-12-16:
- All 28 points as I proposed them (keep the world rig, settle, slope tilt, outdoor framings, spring into `src/ease`, the frame-rate check; drop the drone rig, the tow, the shoulder, scaling, wall pulling, bzr's own game glue).
- Settings file in Luau (`settings.luau`), not JSON.
- Keep bzr's closer camera (about 3 m behind, 10 degrees down) for dungeons too, replacing the 19 m high orbit.
- Walls: "not sure how long keeping the camera outside of walls is going to survive", so what bzr does for walls is written down in `camera.md` (Walls) well enough to rebuild, rather than ported now.

**Why:** a seamless walk through a portal needs a camera that can go through the doorway; the user also wanted live tuning without restarting.

**How to apply:** follow `camera.md`'s order, one commit per step, the user playing between. Settings are client-only and never reach the simulation; the user's tuning constants stay constants.

Progress: step 1 built 2026-12-16 (uncommitted when written): `src/settings` (Luau file, linked declarations so static settings cannot throw, mutable state the reader changes), `ersatsz-settingscheck` (14 checks, 0.25 s, in `build.py check`), the client's `--settings FILE|-` (default `settings.luau` in SDL's pref folder, none with `--headless`), and the old orbit camera's mouse, stick and wheel speeds as a `camera` section.
