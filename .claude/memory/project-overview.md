---
name: project-overview
description: What ersatsz is, engine/version choices, and current state of the prototype
metadata:
  type: project
---

ersatsz is a 3D platformer prototype built in Godot 4.7.2 (Forward+ renderer, Jolt physics). As of 2026-12-07 it is an empty project: `main.tscn` holds a single Node3D. Next planned step: a gray-box scene (floor, light, camera, controllable capsule).

Auto memory is redirected into the repo at `.claude/memory/` via `autoMemoryDirectory` in `.claude/settings.local.json` (absolute path, so machine-specific; the setting is ignored in committed `.claude/settings.json`).

**Why:** the user wants project memory version-controlled alongside the code.
**How to apply:** keep memories here current as the prototype evolves; see [[user-background]] for pacing.
