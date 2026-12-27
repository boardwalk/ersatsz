---
name: world-keeps-running
description: "2026-12-24: the world should feel like it is always running beneath you; two named clocks, awake time and world time, and world time catches up when the server was off"
metadata:
  type: feedback
---

The user, 2026-12-24, on timers of the game: "The philosophy here is essentially that the world should feel like it's always running beneath you."

They started from three clocks: a player clock (logged in: cooldowns, enchantments), a wall clock, and the spawner's, which ran only with a player near. I proposed that the first and third are one, and they took the names and the catching up:
- **Awake time:** while the object is in the simulation. A script takes `sim.turn_seconds` off the seconds left.
- **World time:** always, also while the server is off. `sim:get_world_time()`.

**Why:** a dungeon cleared yesterday should not still be empty today because the server was off or nobody stood near.

**How to apply:** for a new timer, ask whether it should go on without anyone there. If so, store when it is due in world time. Use these two names in talk, code and docs. World time is the simulation's tick, so there is no second counter to send or save apart from the date; how it works is in docs/simulation.md, Time. See [[combat-and-characters]], [[world-is-the-world]].

**Scripts never count ticks, 2026-12-26 (the user):** "counting in ticks is harmful because it depends on the number of times we tick." They want to keep two things possible, neither to be built now: scripts running less often when the CPU is short, and the whole simulation going from 60 to 30 ticks a second "in a crisis", as a "break glass tool", at the same tick on every machine. So times in scripts are in seconds, as moments of world time compared with `sim:get_seconds_since`; nothing waits for an exact tick. Tried with 30 ticks a second in a scratch copy: all durations stayed within a tick, a jump was 10 cm lower (2.37 m instead of 2.47). What is left for a change of rate while running is in `ideas.md`.
