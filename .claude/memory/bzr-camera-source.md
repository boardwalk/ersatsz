---
name: bzr-camera-source
description: where the camera and settings system to port from live: the user's other project bzr (C++), files, branches, and which defaults count
metadata:
  type: reference
---

The user's other project, an Asheron's Call client, is at `/home/boardwalk/Code/bzr` (not `/home/boardwalk/bzr`). Its camera is the starting point for ersatsz's camera rework (agreed 2026-12-16, after choosing to line the camera up through portals, see [[portals]]).

- `runtime/portable/camera_rig.h`: springs (critically damped, half-life, exact with a moving goal), wall `Reach`, the old drone `Rig` and tow `Follow`. No game headers.
- `runtime/portable/camera_world.h`: the world rig (walk and run framings blended by speed, one follow spring) and `Settle` (behind the player by itself, pitch settle, slope tilt). No game headers.
- `runtime/portable/camera.cpp`: glue to the game (AC types, wall sweeps, knobs as tweaks). Take ideas from it, not code.
- `runtime/portable/tweaks.h`/`.cpp`: the live settings file (needs nlohmann/json via `dattool/json_text.h`).
- Branch `outdoor-camera` (one parked commit, 4ae10965a): the inside/outside framing the user wants brought in. Branch `tweaks-editor`: parked in-game editor, AC UI.
- `CAMERA.md` there tells the history, but its defaults tables are stale; the code's defaults on `main` are current, and the user's live tweaks (`~/.local/share/bzr/tweaks.json`) override none of the camera's.
- Frame-rate gate: `tools/camera-rig-test.py`.
- bzr's own notes are in `/home/boardwalk/Code/bzr-memory` (`project_modern_camera.md` has the tuning history and the user's verdicts).
