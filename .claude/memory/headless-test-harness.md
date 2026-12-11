---
name: headless-test-harness
description: Godot prototype only (being retired as of 2026-12-11) - scripted headless drivers for verifying gameplay, and the pitfalls already hit
metadata:
  type: reference
---

This applies only to the Godot prototype, which the user decided to retire on 2026-12-11 ([[engine-direction]]). Delete this memory once the Godot files are gone from the working tree.

Gameplay changes in the Godot prototype are checked with throwaway driver scripts (`extends SceneTree`) run as `godot --headless --path . -s <script>`, kept in the session scratchpad, not the repo. They load a level, set `current_scene`, feed input with `Input.action_press`, and print results. Screenshots use the same kind of script without `--headless`. Run `godot --headless --path . --import` after adding scripts, class_names or autoloads.

Pitfalls already hit (as of 2026-12-11, Godot 4.7):
- Load scenes in `_initialize()`, not `_init()`: autoloads such as `Progress` do not exist yet in `_init()`, and scripts that name them fail to compile.
- When a script builds a level and saves it with `PackedScene.pack()`, instantiate child scenes with `instantiate(PackedScene.GEN_EDIT_STATE_INSTANCE)`, or the saved file is full of redundant overrides.
- Releasing and re-pressing the same action every physics frame never registers as "just pressed"; press on alternate frames.
- Do not change the mouse mode in a screenshot script; it produces a bogus camera angle.
- Keep bots away from floor edges and give every script a hard time limit: a bot that falls reloads the level and leaves freed-object errors looping.
- The auto-repeat attack does not re-aim, so a bot must tap again toward its target.

A bot proves mechanics, not difficulty: it knows where every enemy is and never mistimes anything. See [[keep-it-forgiving]] and [[project-overview]].
