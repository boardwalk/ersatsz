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

Auto memory is redirected into the repo at `.claude/memory/` via `autoMemoryDirectory` in `.claude/settings.local.json`. That file is ignored by git and holds an absolute path, so each machine needs its own copy pointing at its own checkout; without it a session starts with no memory loaded.

**Why:** the user wants project memory version-controlled alongside the code.
**How to apply:** keep memories here current as the project changes; see [[user-background]] for how the user likes to work.
