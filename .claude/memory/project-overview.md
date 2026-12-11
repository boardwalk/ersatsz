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

The user removed the Godot project in commit 307e254 ("Remove Godot project"). Its last state is commit 29364f2: a third-person player controller, a shared attack model and grunt enemy, a metrics gym and a small dungeon "descent" level on a grid block kit, coin pickups and banked coins. Look there only for reference; nothing in it is a starting point for the engine. What the prototype taught about the design is in [[design-direction]].

Auto memory is redirected into the repo at `.claude/memory/` via `autoMemoryDirectory` in `.claude/settings.local.json` (absolute path, so machine-specific; the setting is ignored in committed `.claude/settings.json`).

**Why:** the user wants project memory version-controlled alongside the code.
**How to apply:** keep memories here current as the project changes; see [[user-background]] for how the user likes to work.
