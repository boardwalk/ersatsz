---
name: engine-direction
description: "Decided 2026-12-11: ersatsz moves off Godot to a custom engine built bottom up in C++, with shared-input rollback netcode designed in from the start"
metadata:
  type: project
---

Decided by the user on 2026-12-11, after two days of gray-boxing in Godot: stop gray-boxing, leave Godot, and build the game's engine bottom up.

- **Language:** C++. The only other serious option was Rust; the user has experience with both and likes Rust more "for its modernity", but its compile times and the strength of parts of its ecosystem pushed them away for this project. Baseline "C++ 20 maybe" (their wording, so not final), with strict compiler flags and linters "to keep us in line".
- **Netcode:** shared-input rollback (peers exchange inputs only, every machine runs the same simulation). The user's reason: "if you do get it right, it's easier to keep correct"; no fudging with interpolation, except perhaps a little smoothing so a late input does not cause too large a visible correction.
- **Architecture:** "all the action and reaction and the recorded game state" baked in at the bottom level. My reading: a deterministic simulation that owns all game state, can be stepped, saved and restored at will, and is separate from rendering, audio and input.
- **Open as of 2026-12-11:** which components and libraries to pull in. The user framed this as the real question alongside language; it has not been discussed yet.
- **Sequence the user stated:** commit the Godot work, clean the repo up in a second commit, then start building the engine from there.

**Why:** the user found that gray-boxing cannot prove a design whose value is the whole (an amalgam of proven ideas with no single hook), that Godot's split between editor data and code made them uncomfortable, and that rollback cannot be bolted on later. They want to choose constraints step by step from the bottom up. See [[user-background]].

**How to apply:** treat determinism and rewindable state as a requirement on every simulation decision from the first line (fixed timestep, no hidden engine-owned state, care with floating point and iteration order). Do not propose Godot features or editor workflows. Raise the cost of re-simulating crowds when it bears on a design choice. Game design intent still lives in [[design-direction]]; [[keep-it-forgiving]] still applies.
