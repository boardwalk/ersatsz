---
name: catch-bugs-do-not-hide-them
description: "2026-12-27: no second copies or recovery code to soften bugs in scripts; detect them instead. Scripts that keep state are stopped by the engine since 2026-12-28"
metadata:
  type: feedback
---

Do not soften possible bugs with "dubious methods of protection", such as a second copy of the scripts so that drawing cannot affect the simulation. The user, 2026-12-27: "Similar in spirit to not trying to protect ourselves from bugs by recovering from failures, I don't think we should try to protect ourselves from bugs by having a second copy of the scripts."

**Why:** the copy hid only part of the problem (rollback already breaks a script that keeps state), and cost a second load, a second cache and code to keep both alike.

**How to apply:** when tempted to isolate or recover, propose detecting the mistake instead, or leave it out. The user wanted scripts that keep state between turns to be detected ("some sort of meta table or some sort of Lua feature that can detect this"), and raised it on 2026-12-28, with write-once globals as an idea. Built the same day in the engine (`src/script/kept_state.h`): a script may fill its tables while it loads, then they are read-only, and a function may not set a variable from outside it. It holds for kinds, dungeons and the planner, and also for the scripts in `checks/game` and `checks/dungeon`, which run on the same machine. The interface may keep state. The user preferred a list of what is allowed to one of what is removed, so `src/script/approved_libraries.cpp` lists every function of Luau that these scripts have. See [[live-scripts]], [[no-guards-before-release]].
