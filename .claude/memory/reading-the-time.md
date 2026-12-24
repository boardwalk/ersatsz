---
name: reading-the-time
description: "2026-12-23: one access point for the clock, src/timing over std::chrono; one time per frame passed as `now`; a text lint lists who may read it"
metadata:
  type: feedback
---

The user asked for time to be read consistently. In bzr many uses of `std::chrono` crept in and had to be consolidated into times captured at certain points. Two values that are meant to be the same must come from one reading, and a delta between two readings "should be a specific decision".

- `src/timing/timing.h` is the only code that reads the clock: `Stopwatch` for a duration, `Deadline` for a limit, `get_time()` only in the files listed under `CLOCK_READS` in `tools/lint.py`.
- The frame loop reads the time once, after the input events, and passes it on as `now`. SDL's event times are converted to our clock as events arrive (`src/bindings/event_time.h`); the offset is measured every frame because the clocks drift.
- `std::chrono` rather than SDL, because most programs do not link SDL and its times are plain integers. The user had leaned towards SDL and agreed after hearing this.

**Why:** "we weren't getting different values when we intended to get the same one."

**How to apply:** pass the frame's `now` down instead of reading the clock again. The user is wary of lints that make things slow: keep new ones to a cheap text search, and say what they cost. The simulation still counts ticks only; see [[draw-between-ticks]].
