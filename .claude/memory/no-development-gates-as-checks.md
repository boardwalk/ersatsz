---
name: no-development-gates-as-checks
description: 2026-12-16: don't keep or port measures used while building something as permanent checks; checks must be able to catch a real regression
metadata:
  type: feedback
---

A check that was a tool for building something (bzr's camera frame-rate gate, ported as `ersatsz-cameracheck`) was removed before it was committed. The user: "This seems more like an at development time thing that got left in, rather than something we should copy. It's one of those things we've never seen fail unless we've intentionally made it fail and will stay around forever and not really contribute."

**Why:** a permanent check costs a program and check time forever. A check of closed-form maths, or of code nobody will change without already looking at it, catches nothing.

**How to apply:** before adding a check to `build.py check`, say what regression it would catch that someone would otherwise miss. Measurements made while building (frame-rate comparisons, tuning sweeps) are run by hand in the scratchpad and reported, not committed. When porting from bzr, don't copy its gates by default. Related: [[check-budget]], [[no-unused-support]].
