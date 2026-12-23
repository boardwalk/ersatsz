---
name: easing-library
description: src/ease is the project's library of curves and followers for gradual change, started 2026-12-11 at the user's request; use and extend it instead of writing one-off smoothing
metadata:
  type: project
---

On 2026-12-11 the user said the linear room dissolve looked "a little unpolished" and that smoothing is "something we're going to need to do many times during this overall project", so "having a library of ways to smooth and ease things would probably be a good idea to have and start".

Started as `src/ease/ease.h` (module `ease`, namespace `ease`): curves over 0 to 1 (`ease_linearly`, `ease_in`, `ease_in_strongly`, `ease_out`, `ease_out_strongly`, `ease_in_out`, `ease_in_out_strongly`), `mix`, and followers `move_toward` (bounded step) and `ease_toward` (halves the distance every half life). Everything but `ease_toward` is constexpr add-and-multiply, checked by static_asserts in the header, and safe for the simulation; `ease_toward` uses exp2 and is not.

Since the dissolve was removed on 2026-12-12 nothing uses the library; it is still built, and the client no longer lists it in `uses` in `build.py`.

On 2026-12-12 I proposed removing it as unused; the user decided: "Let's keep the easing library." It stays, built and unused, until something eases again.

**How to apply:** reach for `ease::` whenever something changes gradually, and add a new curve or follower there, with a static_assert, when a new shape is needed. Which curve looks right is the user's call: the first use (`ease_in_out` on the dissolve and the sky-to-dark background) is my pick, not something they chose. See [[seeing-into-spaces]].
