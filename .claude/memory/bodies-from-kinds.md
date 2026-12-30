---
name: bodies-from-kinds
description: "2026-12-30: a kind's get_body returns a capsule or a box from the object's values, like get_look; every object has a full 3D orientation that turns both; no special values `walks`, `box` or `facing`"
metadata:
  type: project
---

The user wanted the fixed size gone, because "objects will have different sizes and shapes, and they might change". They wanted the pattern of looks. Example they gave: solid projectiles that have landed (tried, works with three lines in `projectile.luau`; not in the game).

- `get_body(self)` returns `{ shape = "capsule", from, to, radius }`, `{ shape = "box", size, middle }` or nil, in the object's own directions (x forward). One shape for moving, bumping and being hit. Radius 0: nothing touches it, but it moves (flying). The shapes of the game are in `assets/kinds/shared/bodies.luau`.
- I had proposed `sim:get_body(object)` for the locks; they asked what for, and it was not needed (`other.health` says who is a character or a baddie).
- The dead run the normal `movement.step`, and may lie on each other. I had written a second way of falling to prevent piles, justified by a made-up test of ten dead baddies on one spot. The user had it removed: "I think we're trying to retain something that we don't need to. And I especially don't need contrived tests reinforcing that." They had already said on 2026-12-26 that the dead should "just do that and pile up if they do" ([[combat-and-characters]]), which I had not looked up. The old pile check went too. Do not build against a problem that only my own test shows (see [[discard-over-keep]]).
- **Doors:** I had left them with a special value `box`. The user: "I don't understand why a door wouldn't just have a body of kind box". That something comes and goes, or stands still, is no reason for another mechanism. The engine sorts out how each shape is simulated.
- **Orientation:** I then proposed only a turn around the vertical axis. The user was annoyed: "we should just fucking give objects an orientation, full 3D orientation. Yaw, pitch, roll, the whole thing. I don't know why you're trying to be so minimal here for a basic feature in the engine. We will eventually have dynamic bodies". See [[basic-features-whole]].
- `world::Orientation` (src/world/orientation.h), saved with the object; scripts get an opaque value like a position, and `object.forward`.
- To compare movement across a change of what is saved: hash only id, kind, position and velocity in two scratch copies (`StateHasher`), built with ninja directly.

Since the same day a body also says its motion and mass, and radius 0 is now `solid = false`: see [[dynamic-bodies]].

See [[engine-and-game]], [[combat-and-characters]], [[no-unused-support]].
