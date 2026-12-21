---
name: project-overview
description: "What ersatsz is and where it stands: a custom C++ engine being started, after a Godot gray-box prototype that now lives only in git history"
metadata:
  node_type: memory
  type: project
  originSessionId: f446dbee-1b87-437f-95c8-2c104afaecdd
  modified: 2026-12-08T01:43:42.820Z
---

ersatsz is a 3D action/platformer project. From 2026-12-07 to 2026-12-11 it was a gray-box prototype in Godot 4.7.2. On 2026-12-11 the user decided to build a custom engine bottom up in C++ instead; see [[engine-direction]].

The user removed the Godot project in commit 307e254 ("Remove Godot project"); its last state is commit 29364f2. Look there only for reference; nothing in it is a starting point for the engine. What the prototype taught about the design is in [[design-direction]].

What exists as of 2026-12-11 is a skeleton: `build.py` (the single build entry point, run with `uv run build.py`), `src/sim` (a placeholder simulation), `src/headless` and `src/client` (two programs that step it), `tools/` (Linux setup and release publishing for CI) and `.forgejo/workflows/ci.yml`. The agreed design for the real simulation is in [[sim-architecture]]; how to build and check things on each machine is in [[verifying-builds]].

**Layout since 2026-12-21 (the user's cleanup, agreed order: moves, a shared helper for the checks, one PNG writer and one FNV, splitting `world`):** `src/` holds only the game's own code, flat, one folder a module, included as `"module/file.h"`; `checks/<area>/` the check programs (`ersatsz-<area>check`; `checks/sim` was `src/headless`, `checks/pictures` the reference pictures); `tools/` the C++ tools (`mapgen`, `store` as `ersatsz-store`, `luaucheck`, the user's choice over a `programs/` folder) beside the Python scripts; `docs/` the design notes. A check's or tool's own headers are included by their bare name. `build.py`'s `check()` and `tool()` declare them. `world` was split 2026-12-21 into four modules, each its own namespace: `world` (positions, pieces, spaces, `world::Level` with `Portal`, `Lock`, `Land`; `world::Dungeon` was renamed `Level`, since any level is one, land included), `land` (map, beds, land, `cut`, `walk` with `way_on_foot`), `dungeon` (plan, room pieces, `made`, `first`, awkward: only making dungeons) and `places` (sites, trails, journeys, `Places`; stored forms in each part's `kept.h`). The user's rule: no misnomer baked in — dungeons are one thing placed among many to come, so `dungeon::` is dungeon making only and `places::` is placing anything; names elsewhere follow (`view/level_view`, `LevelMeshes`, `client/level_stage.cpp`, `LevelStage`). Inside `places`, a site's `dungeon` field is still a dungeon, since the only kind of site so far is one. Later, by the user: split long files logically, perhaps with a lint on length.

Auto memory is redirected into the repo at `.claude/memory/` via `autoMemoryDirectory` in `.claude/settings.local.json`. That file is ignored by git and holds an absolute path, so each machine needs its own copy pointing at its own checkout; without it a session starts with no memory loaded.

**Why:** the user wants project memory version-controlled alongside the code.
**How to apply:** keep memories here current as the project changes; see [[user-background]] for how the user likes to work.
