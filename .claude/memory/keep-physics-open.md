---
name: keep-physics-open
description: Never suggest removing Jolt's Update, or anything else that rules out bodies that move by themselves, just because there are none yet
metadata:
  type: feedback
---

On 2026-12-29 the user rejected SIM-19 of the code review and had it struck out: to stop calling Jolt's `Update` in each partition and shrink its limits for pairs and contacts, because all bodies are static today. "Just because we don't have any dynamic bodies does not mean we won't. And I absolutely do not want to put limitations in like that."

**Why:** the physics engine was chosen partly for its dynamics ([[engine-direction]]). That nothing uses an ability yet is no reason to close it off, least of all for a gain of about 1 µs.

**How to apply:** do not suggest this again, in a review or as a cleanup. Keep the call, the job system and the room for pairs and contacts. My reading: more generally, do not propose removing or narrowing a basic ability of the engine only because the game does not use it today. [[no-unused-support]] is about variants that lost out, not about this.
