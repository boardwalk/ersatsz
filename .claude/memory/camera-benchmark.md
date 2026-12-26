---
name: camera-benchmark
description: "the user's measure for the camera: with only the left stick and no manual camera turning, the automatic camera must be good enough"
metadata:
  type: feedback
---

On 2026-12-26 the user named the benchmark for the camera: "if someone doesn't want to adjust their camera, the automatic movement of the camera when they are just using the left joystick to move is good enough." It was also their goal in bzr ([[bzr-camera-source]]).

**Why:** many players never touch the right stick.

**How to apply:** judge every camera change with the camera's own turning only. Two sides count: the player sees where they are going, and the camera stays calm. Manual turning must work, but never be needed. See [[camera-rework]].
