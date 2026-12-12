---
name: frame-capture
description: "Task the user noted for later on 2026-12-12 — record what went into a frame so it can be replayed exactly, instead of diagnosing from a screenshot; open whether it captures the camera only, the simulation state too, or both"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-12T15:07:20.916Z
---

On 2026-12-12 the user asked me to note, as a task for later and not to build now, a way to record a frame so that it can be replayed.

**What the user said**
- The problem: several times during the dungeon view work they gave me a screenshot and I had to work out what was happening, which "seems a little bit unnecessary".
- It "would go along with the record and replay of whole sessions", but "probably also makes sense to have separate as a tool", so that "we can easily reproduce exactly what went into a frame".
- The danger they named: a frame is specific to a particular simulation state, "which might not be reproducible by itself".
- The counter-argument they named: most of the time a screenshot from a particular camera position is all that is needed, and the rest of the world's state is not.
- Undecided: "I don't know if we want both options or just one".

**Why:** diagnosing from pictures cost iterations. What I did instead each time is in [[verifying-builds]]: patch the stage to freeze the bot at a tick and set the camera by hand.

**How to apply:** do not start this unprompted. When it comes up, the choice to put to the user is camera-only capture against full-state capture, or both. Mine, not confirmed: have F12 write a small file beside the picture holding the scene, the camera and the tick, and add an option that draws a frame from such a file; treat full simulation state as part of session record and replay in [[sim-architecture]], where inputs are already the journal. See [[seeing-into-spaces]] for the work that prompted it.
