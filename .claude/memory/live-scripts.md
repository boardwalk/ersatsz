---
name: live-scripts
description: "2026-12-27: scripts and the tick rate to be changed while a world runs, all machines at the same tick; the user's decisions (fail fast, scripts stay in packages, able to hide some later) and the five steps; steps 1 to 3 built"
metadata:
  type: project
---

The user, 2026-12-27, wants scripts reloaded while a server runs, "a pretty powerful debug tool" that also gives live editing of values, and later in a networked game with "everybody switch over to them atomically, just like we would need for changing the tick rate". They want it planned as one, "because I don't want to do things multiple times".

**Decided by the user:**
- **At first a trigger file, not watching the folder** (gone since the command `reload_scripts`): "It could just be a trigger file you drop in a directory to say, all the scripts are in place, please reload and delete this file", so `touch` reloads. Their reason: a server that checks out another branch must never run half old and half new scripts. They also dislike looking at files over and over ("pull versus push") for settings and bindings, "a nit for later".
- **Later that day the user chose to remove the trigger file**, and it is gone: the command `reload_scripts` does the same ([[server-commands]]).
- **The program ends when a script fails**, as before: "I would rather just fail fast." They tried recovering from script errors before and it was a mess, and it risks bad values in the database. No recovery code. Since 2026-12-27 this holds for the planner too, which logged an error once and placed nothing before; it runs on `script::Machine` like the others, so it may use only the approved functions.
- **Scripts stay in the packages** and everything is sent for now, like the map. But do not build anything that stops the host from later sending only the scripts that a client may run, to hide things like boss fights.
- They did not object to: the map stays on HTTP (41 MB, and our transport does at most about 1.1 MB/s), scripts of the interface are not sent (the menu needs them first, and they see passwords), no cache for scripts (about 36 KB compressed).

**Steps:** (1) one set of scripts in memory, given to all that run a world: built 2026-12-27 (`src/script/scripts.h`, `WorldInfo::scripts`); the same day tidied at the user's asking, so that scripts become an object once, at the edge, and the rest takes that and never the text: `sim::Kinds` for kinds, `dungeon::Generator` for dungeons; (2) send it to clients and keep it in recordings, without the planner, which only hosts run: built 2026-12-27, as plain text in `WorldInfo` (154 KB, about nine ticks); (3) switch kinds and the planner while running: built 2026-12-27 (`src/game/host_scripts.cpp`; begun by the command `reload_scripts`; `ScriptsComing` carries the set apart from the ticks, and the change `ScriptsSwitched` names its version; the scripts of dungeons are held back until step 4, with a warning); (4) dungeons, remade from their seeds with the new scripts, only after sites are objects ([[sites-as-objects]], agreed 2026-12-27); (5) the tick rate by the same change, once world time is kept apart from the count of ticks.

**The interface reloads by the same trigger (user, 2026-12-29):** they asked why it looked at the disk at all after loading "unless it was triggered by the server". The watching of its files is gone: `interface::Host::reload` runs when the world's scripts change version, and reads the client's own files. They are still not sent, since they see the password as it is typed and a stranger's server could take it. A game played alone and the main menu need a restart to show a change.

**One copy of the kinds, with their cache and version (user, 2026-12-27):** the cached answers of scripts were spread over drawing and the simulation, compared by address and reset by hand, which the user found "gunky". Now `sim::Kinds` has them and its version, and drawing uses the simulation's `Kinds` instead of a Lua state of its own. That second state only hid scripts that keep state, see [[catch-bugs-do-not-hide-them]].

**How to apply:** the host numbers its versions, so that no client needs every script to know which version it has. A follower's confirmed and predicted worlds can be at different versions for a few ticks, so scripts are passed along and never global. See [[tick-rate]], [[things-and-partitions]], [[engine-and-game]], [[no-guards-before-release]].
