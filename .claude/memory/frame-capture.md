---
name: frame-capture
description: "2026-12-16 the user decided: every play session is recorded automatically, so either of us can point at a recording instead of reproducing; to be built before chasing the next portal glitch (first noted 2026-12-12)"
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

**Decided 2026-12-16:** while chasing a one-frame black flicker when passing through a portal (camera step 7), the user said record and replay comes first: "it probably makes sense if every single play session is automatically recorded. So whenever I see something happen or you see something happen, we could just point at a recording and never have to try to reproduce it", and no more temporary patches to find bugs. They offered to stash the pending step 7 work if needed. Design proposed to them the same day, awaiting their steer when written.
