---
name: dynamic-bodies
description: "2026-12-30: dynamic bodies in the physics engine, and characters and baddies as ordinary dynamic bodies that a script moves with forces; Jolt's character controller is gone; triggers and the ball trap are next, then tilted portals"
metadata:
  type: project
---

The user wrote an outline (their own file, no longer in the repository), and wanted the character controller replaced by "a real physical body": the shortest way out of "our lack of imagination". They do not mind that it feels different: "it is still a early first cut". Locked rotation "with a light touch", so it is a setting of a body (`locks_rotation`).

- How it works: docs/simulation.md, Bodies and Moving. The controller is all in `assets/kinds/shared/movement.luau`; the engine has only motions, `sim:push`, `sim:cast`, `sim:get_contacts`.
- Agreed changes to the outline: ride height 0.55 m instead of 0.25 (steps of half a metre), the spring solved implicitly instead of `w * dt < 0.5`, a limit on the reaction force, and gravity of its own for characters.
- Found while building: in the air the capsule has to go down to the feet, or short jumps get onto ledges; the feet must ignore light bodies, or a small ball carries one off.
- Restoring is exact with Jolt when the body ids are the same, its contacts and last time step are saved, and `mUseBodyPairContactCache` is off (it would take an old result for a new shape). Collectors break ties by body id, so nothing has to be put in order.
- Reviewed the same day; six findings fixed. Jolt wakes no neighbours when a body is removed, changed or put elsewhere, so `wake_around` does. A client may be told of a place late, so only bodies right over changed ground are woken, or it would differ from the host.
- Changing the body from short to long inside a step throws it out: hence the value `tucked`.
- Staying on ramps in a sprint is on purpose. The user pointed out that a real body would fly off; letting a sprint do that is an idea for when the trap is in.
- The trap was built 2026-12-30 in Luau alone (`boulder_trap`, `boulder`, a `knock` in `hurt` messages), on ramps of passages, because the normal world is flat. Ideas left: a body that only reports contacts, damping, letting a sprint fly off a ramp.
- Portals with a full orientation were built 2026-12-30, see [[portals]]. A character that comes out tilted has a free rotation until `movement` has turned it upright.

See [[bodies-from-kinds]], [[basic-features-whole]], [[keep-physics-open]].
