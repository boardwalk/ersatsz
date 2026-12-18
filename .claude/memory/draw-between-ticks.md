---
name: draw-between-ticks
description: "2026-12-16 the user: fixed 60 Hz tick stays, but no 60 fps cap; what only shows (camera, particles, fades) runs per frame, only simulated things are blended between ticks; game/ module holds what ticks"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-17T04:59:21.750Z
---

On 2026-12-16 the user said: "I think the fixed time step is the right move, but a 60 FPS cap on any game in the year of our Lord 2026 is not really okay." Then, on whether the camera belongs on the tick: "anything that doesn't actually affect gameplay should not run in the simulation so it can run at any rate." They chose option B: the camera and everything else only seen run once per drawn frame with real seconds; only simulated things (the character now, enemies later) are blended between the last two ticks; recordings store each frame's length. Built the same day: `Stage::frame(seconds, between)` after the frame's ticks; camera, flying, fades, land streaming and which place is looked into run there. The character is drawn by cubic Hermite from the two ticks' velocities when they agree with the step within 3 cm, else linearly; facing the short way; a step over 2 m is drawn as a jump; every camera cut snaps it; at a portal the tick-before state is carried through the doorway so it is drawn coming out. The camera's early carry at a portal waits until the drawn character is through.

They asked for structure that nudges new code the right way (their example: a particle system must not run on ticks), but declined a build check on includes: "I don't want to get too fancy... I'm hoping it'll be obvious enough from the existing structure." Built the same day: `src/game` (module `game`, uses world, physics, sim, bot; no render, no SDL) holds what ticks: level as the game has it, places/player/journey, partition, bot, site search, keeping the world. The client's stage holds a `game::Game` and its own copy of the level for drawing. Since 2026-12-18 that module is `src/host` (`host::Host`), reached by the stage over `host::Link`: see [[play-modes-architecture]].

**Why:** retrofitting per-frame presentation and blending gets dearer with every moving thing added; the user compared it to building determinism first.

**How to apply:** never propose dropping the fixed tick or treating 60 fps as the ceiling. New things that are only seen go in the client and run per frame; new things that change what happens go in `game`. See [[sim-architecture]], [[frame-capture]].
