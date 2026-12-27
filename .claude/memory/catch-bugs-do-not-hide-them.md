---
name: catch-bugs-do-not-hide-them
description: "2026-12-27: no second copies or recovery code to soften bugs in scripts; detect them instead. The user plans to look into catching scripts that keep state, in the engine or else by lint; not now"
metadata:
  type: feedback
---

Do not soften possible bugs with "dubious methods of protection", such as a second copy of the scripts so that drawing cannot affect the simulation. The user, 2026-12-27: "Similar in spirit to not trying to protect ourselves from bugs by recovering from failures, I don't think we should try to protect ourselves from bugs by having a second copy of the scripts."

**Why:** the copy hid only part of the problem (rollback already breaks a script that keeps state), and cost a second load, a second cache and code to keep both alike.

**How to apply:** when tempted to isolate or recover, propose detecting the mistake instead, or leave it out. The user plans to look into detecting scripts that keep state between turns: "some sort of meta table or some sort of Lua feature that can detect this", and "if we can't build it into the engine, it might have to be a lint". "We shouldn't do it now", so wait for them to raise it. It is in `issues.md`. See [[live-scripts]], [[no-guards-before-release]].
