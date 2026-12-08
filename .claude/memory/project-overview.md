---
name: project-overview
description: "What ersatsz is, engine/version choices, and current state of the prototype"
metadata:
  node_type: memory
  type: project
  originSessionId: f446dbee-1b87-437f-95c8-2c104afaecdd
  modified: 2026-12-08T01:43:42.820Z
---

ersatsz is a 3D platformer prototype built in Godot 4.7.2 (Forward+ renderer, Jolt physics). As of 2026-12-07: `main.tscn` is a gray-box level (CSG blocks with collision, sky, sun) plus an instance of `player/player.tscn`, a CharacterBody3D third-person controller (`player/player.gd`, camera-relative movement, spring-arm camera, mouse + gamepad). Input actions and physics layer names (1 world, 2 player) are in `project.godot`.

Scene/script files are hand-written and validated by running Godot headless with a scripted-input driver (`godot --headless -s <script>`); the editor adds uid/unique_id fields when it re-saves them.

Auto memory is redirected into the repo at `.claude/memory/` via `autoMemoryDirectory` in `.claude/settings.local.json` (absolute path, so machine-specific; the setting is ignored in committed `.claude/settings.json`).

**Why:** the user wants project memory version-controlled alongside the code.
**How to apply:** keep memories here current as the prototype evolves; see [[user-background]] for pacing.
