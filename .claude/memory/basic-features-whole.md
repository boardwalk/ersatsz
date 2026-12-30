---
name: basic-features-whole
description: 2026-12-30 feedback: a basic engine feature (such as an object's orientation) is built whole and general, not cut down to what the game needs today
metadata:
  type: feedback
---

When objects needed to be turned, I offered only a turn around the vertical axis, "until something needs more". The user, sharply: give objects "full 3D orientation. Yaw, pitch, roll, the whole thing. I don't know why you're trying to be so minimal here for a basic feature in the engine."

**Why:** "do we need it?" ([[discard-over-keep]], [[engine-and-game]]) is about game rules in the engine, special cases and things kept out of habit. Basic concepts that any engine has (position, orientation, body shapes) should be there in full, because dynamic bodies and more will come ([[keep-physics-open]]).

**How to apply:** ask which of the two it is. For a basic concept, propose the general form at once, and do not argue from what today's game uses. Limits that come from how our code is now are not reasons: change the code.
