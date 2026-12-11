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
- **Build, decided 2026-12-11:** a Python script run through uv writes a Ninja file and is "the glue" (`build.py`). Clang everywhere, with the major version pinned on every machine that builds. SDL3 as the platform layer, built from source, because the user has had to patch SDL before and expects to again. Targets are Linux, Windows and macOS from the start; consoles are a later possibility to stay compatible with.
- **Linux target, stated 2026-12-11:** Linux builds should run on a Steam Deck, and the user suggested building in a Steam Runtime 4 ("steamrt4") image. CI therefore builds inside Valve's steamrt4 SDK image. The x86 Linux machine that runs CI is also one the user expects to develop on a lot.
- **Scripting, raised 2026-12-11 and not yet discussed:** the user would "probably like to bring in some sort of scripting language" for game logic, so changing it does not need a build cycle and a new process. Putting all logic in C++ is "strictly speaking, an option". Whatever is chosen has to live inside the deterministic, rewindable simulation (my observation, not yet raised with the user).
- **Still open:** other components and libraries, the numeric model (floating point under strict rules or fixed point), and the graphics API.
- **Sequence the user stated:** commit the Godot work, clean the repo up in a second commit, then start building the engine from there.

Further requirements the user stated on 2026-12-11 while discussing state architecture (requirements, not yet a chosen design):
- The eventual goal is "something fairly large scale": thousands of entities spread across a larger world. State must be breakable into smaller pieces that are not causally linked, so independent pieces can run on different threads. Do not assume a single small world that is copied whole each tick.
- There is a server as well as clients. The user's current view is that both may need to roll back their partitions when an input arrives late.
- Not all client state is shared. Local state such as GUI layout sits outside the shared simulation, with a boundary where inputs are not shared. The user would still like to be able to replay an entire session, local inputs included, for testing.
- Saving and loading state to storage must be designed in from the start, integrated with the same architecture.
- ECS was discussed as one option among several; the user leaned toward a change journal for the partitioned case. I argued for partitions that interact only through next-tick messages, each small enough to snapshot by copy, with the input log as the journal. Nothing was decided.

**Why:** the user found that gray-boxing cannot prove a design whose value is the whole (an amalgam of proven ideas with no single hook), that Godot's split between editor data and code made them uncomfortable, and that rollback cannot be bolted on later. They want to choose constraints step by step from the bottom up. See [[user-background]].

**How to apply:** treat determinism and rewindable state as a requirement on every simulation decision from the first line (fixed timestep, no hidden engine-owned state, care with floating point and iteration order). Do not propose Godot features or editor workflows. Raise the cost of re-simulating crowds when it bears on a design choice. Game design intent still lives in [[design-direction]]; [[keep-it-forgiving]] still applies.
