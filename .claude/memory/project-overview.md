---
name: project-overview
description: "What ersatsz is and where it stands: a Godot 4.7 gray-box prototype being retired in favour of a custom C++ engine"
metadata:
  node_type: memory
  type: project
  originSessionId: f446dbee-1b87-437f-95c8-2c104afaecdd
  modified: 2026-12-08T01:43:42.820Z
---

ersatsz is a 3D action/platformer project. From 2026-12-07 to 2026-12-11 it was a gray-box prototype in Godot 4.7.2 (Forward+ renderer, Jolt physics). On 2026-12-11 the user decided to retire that prototype and build a custom engine bottom up in C++; see [[engine-direction]].

What the Godot prototype contains, for reference while it is still in the repo or its history: a third-person player controller (`player/`), a shared attack model and a grunt enemy (`combat/`, `enemies/`), a metrics gym and a small dungeon "descent" level built from a grid block kit (`levels/`, `blocks/`), coin pickups and a banked-coins autoload (`pickups/`, `game/`). The user planned to commit it, then clean the repo up in a second commit. Check the repo before assuming any of these files still exist. What the prototype taught about the design is in [[design-direction]].

Auto memory is redirected into the repo at `.claude/memory/` via `autoMemoryDirectory` in `.claude/settings.local.json` (absolute path, so machine-specific; the setting is ignored in committed `.claude/settings.json`).

**Why:** the user wants project memory version-controlled alongside the code.
**How to apply:** keep memories here current as the project changes; see [[user-background]] for how the user likes to work.
