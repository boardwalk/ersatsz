---
name: catch-bugs-do-not-hide-them
description: "2026-12-27: no second copies or recovery code to soften bugs in scripts; detect them instead. Since 2026-12-29 also for the store: one loud error that ends the program, no states in between to watch for"
metadata:
  type: feedback
---

Do not soften possible bugs with "dubious methods of protection", such as a second copy of the scripts so that drawing cannot affect the simulation. The user, 2026-12-27: "Similar in spirit to not trying to protect ourselves from bugs by recovering from failures, I don't think we should try to protect ourselves from bugs by having a second copy of the scripts."

**Why:** the copy hid only part of the problem (rollback already breaks a script that keeps state), and cost a second load, a second cache and code to keep both alike.

**How to apply:** when tempted to isolate or recover, propose detecting the mistake instead, or leave it out. The user wanted scripts that keep state between turns to be detected ("some sort of meta table or some sort of Lua feature that can detect this"), and raised it on 2026-12-28, with write-once globals as an idea. Built the same day in the engine (`src/script/kept_state.h`): a script may fill its tables while it loads, then they are read-only, and a function may not set a variable from outside it. It holds for kinds, dungeons and the planner, and also for the scripts in `checks/game` and `checks/dungeon`, which run on the same machine. The interface may keep state. The user preferred a list of what is allowed to one of what is removed, so `src/script/approved_libraries.cpp` lists every function of Luau that these scripts have. See [[live-scripts]], [[no-guards-before-release]].

**One loud error, no middle states (user, 2026-12-29):** asked if a server should play on with a warning while its disk is full, the user chose to stop, "like we do for failed scripts. I'd rather have a single error case we can alert on than 'middle states' we have to monitor for and handle individually. This way, a non 0 exit code with logging is loud and actionable, even if it leads to downtime." So `store::Store` logs and aborts when it cannot write or read (`stop` in `src/store/store.cpp`), and the code that saved lost things again is gone. For other failures of the machine under a server, propose the same first, not retrying or a degraded mode.
