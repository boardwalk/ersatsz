---
name: tick-rate
description: "2026-12-26: the tick rate is a host's setting read when a world starts (host.tick_rate, 15 to 120, default 60), told to clients; code keeps times in seconds; changing it while running is only an idea"
metadata:
  type: project
---

The user, 2026-12-26: "we ought to be able to set the game to a different tick rate on startup and have everything work", as "general code cleanliness work", in the same way as different frame rates. They accept that the results are not exactly the same. Their worry was objects passing through others at a low rate: nothing does, because every move is swept.

**Why:** a tool to have ready for a host that cannot keep up, and higher rates may be useful one day. They first wanted 60 to 30 "in a crisis"; changing it while running was not wanted then. Since 2026-12-27 it is: the rate becomes a fact of the world and the setting goes, see [[server-commands]].

**How to apply:** new C++ code that means a time keeps it in seconds and uses `timing::TickRate`; only what is about ticks themselves is counted in ticks. The rules for scripts are in docs/simulation.md, Tick rate. The engine's checks run at 60 and many of them count ticks, so they fail when `kDefault` is changed; the game's checks passed at 15, 30, 60 and 120. A scratch copy synced with `rsync -a` keeps old file dates, so ninja may leave stale objects: touch the sources before comparing builds. See [[world-keeps-running]], [[draw-between-ticks]].

Since 2026-12-27 there is also `debug.game_speed` (0 to 1, live), which the user wanted for looking closely at hit tests: the client's clock is slowed, so ticks come less often and stay the same. It is not a change of tick rate. It works only in a game of one's own that nobody can join, because a host receives only during its ticks. `client::Elapsed` carries the game's time and the real time to the camera. Stepping one tick at a time was mentioned, and waits because it needs a button (no debug actions among the key bindings).
