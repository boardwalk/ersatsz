---
name: sharding
description: "2026-12-27: sharding the server (one world, several processes, possibly several boxes): the user's answers, the options I set out, the limits measured; the same day turns went onto threads and the loops over the whole world were removed; no shard built"
metadata:
  type: project
---

The user, 2026-12-27, asked what it would take to shard the server: still one world, but several processes, possibly on several boxes, that talk to clients and simulate. They named three questions: which shard works on what, sharing a store, and timing.

**The user's answers (2026-12-27):**
- The driver is "being able to support more load than a single machine can service". Goal: "scalability without too much operational complexity", and "getting ahead of possible load before we have it, because at that point it's too late".
- Numbers of players are "indeterminate"; "we probably need to find the limits in terms of players in a single area and players total".
- One datacentre. They would like several for locality, but do not think it feasible at 60 ticks or more.
- If a shard dies, the world may stop, "if that is quite a bit easier".
- One to three ticks for effects between shards is acceptable; ownership of partitions can be coordinated to make it rarer still.
- "I'd prefer not having a front door unless there's a reason, and if there is, I would like to hear it." I found no strong one: clients connect to shards directly, and log in at the world process.

**What I recommended (mine; not yet agreed as a plan):** a shard owns whole groups of awake columns, never part of one (groups one client holds stay together); one world process owns the store, accounts, the directory of who has which columns, id blocks, claims of ground and the planner; a shared clock that each shard keeps to by itself, no lockstep; a hand-off saved as one batch; a dead shard stops the world. First step would be splitting `game::Host` into world tier and shard inside one process. Splitting inside a group needs lockstep and only pays if clients also hold less than a group (the band put off on 2026-12-20, see [[telling-clients-what-they-need]]).

**Measured 2026-12-27** (scratch program linking the release objects, in-process clients, flat land, real scripts, Ryzen AI Max+ 395, one thread; the program was not kept):
- Players each alone, 2 km apart: 14 ms a tick at 100, 35 ms at 200. Two causes found by profiling, neither fixed when written: `ObjectTurn::find_near` walks every awake column of the world on each call, and `Simulation::reload_ground` rebuilds all ground whenever any place is made (stalls of 340 ms at 200 players, 700 ms at 400). With `find_near` walking only the nine columns, in a scratch copy: 7.4 ms at 100, 11 ms at 200, 22 ms at 400, so about 0.055 ms a lone player.
- Players in one spot: simulation alone 1.8 ms at 100 and 4.9 ms at 200; with followers 3.0 and 9.7 ms, plus encoding 3.7 and 14.6 ms (each client is told every input, so it grows with the square; 190 kB/s a client at 100 before compression). A client's own simulation of the crowd is 1.7 ms a tick at 100, and it repeats several ticks after each wrong guess. So a crowd is limited by clients and by what is sent, not by the server's simulation; sharding does not help it.

**Built 2026-12-27, at the user's word ("let's fix the 2 faults. And then step partitions on threads"; they also said a single core "makes the results not very true to life", and that bandwidth "feels fixable", perhaps by sending fewer ticks, but is "not the concern right now"; uncommitted when written):**
- Both faults: `find_near` walks nine columns, and `Simulation::reload_ground(areas)` makes only the ground over the changed places again.
- `work::run_for_each(count, job)` and `work::get_lane()` (docs/work.md). Columns take their turns on threads when 64 objects or more are outside the fullest column; partitions finish their ticks, and get what is near them, on threads from 16 partitions. Each lane has its own script machine (`ScriptLanes` in sim/scripts.cpp) and physics scratch memory. A used object's turn has no body, and makes objects with ids of the user's column. `Partition` is now in sim/partition.h and the turn in sim/object_turn.h.
- Other loops over the whole world that the profile showed, all removed: every chunk's shape swept when any ground changed (now a count of users), the groups of awake columns made again every tick, the server going through players for every client, places loaded for every player every tick, every sleeping column looked at for forgetting, and every client redoing its places when any place changed (now told by area, `Host::has_place_changed`).
- After: players each alone 2.4 ms a tick at 100, 4.2 at 200, 8.3 at 400, 19 at 800 (32 threads), with no stalls. A crowd in one column is as before (2.9 ms at 100, 10 at 200). What is left is in issues.md under Simulation.
- Checked by the scratch load test (host on threads against a follower, hash for hash) and a thread-sanitizer run of it; five checks of the loop in `ersatsz-workcheck`. A permanent check of threads against one thread is not built (in issues.md).
- To measure again: a scratch program that links the release objects without the host check's own, joins N trusted clients to an unsaved world, moves them with `MoveCharacter`, sends an input a tick and times `run_tick`. perf works only as `perf record -e cpu-clock:u` here, without call graphs.

**How to apply:** threads came before processes, and are built. Measure before the next step: the rest of a tick is one thread's work. Do not propose a front door, several datacentres or recovery from a dead shard. See [[play-modes-architecture]], [[things-and-partitions]], [[discuss-before-reworking]].
