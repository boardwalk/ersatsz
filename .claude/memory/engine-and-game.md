---
name: engine-and-game
description: "2026-12-25, standing rule: the engine (src) knows nothing of the game, which is the engine plus the Luau scripts; game behaviour is checked in Luau (checks/game), never from C++; far fewer checks; the cleanup in three steps, all done"
metadata:
  type: feedback
---

The user, 2026-12-25, turning down a commit of finished work: "We keep seeming to bleed game-related code into the client, and it keeps happening." "The engine should be the engine, and the game should be the engine plus the scripts." On checks: "I can hardly think that the amount and the rate at which we are gathering them is actually necessary or helpful"; "you habitually write these with every little bit of code you write"; the engine "should be a little bit more obviously correct or not, and shouldn't need all of these tests"; "if we want to test locks, that should be testing directly against the Lua scripts, probably in Lua and not in C++".

**Why:** a game word in C++ means every change to the game changes the engine too, and engine checks that load the game's scripts fail for reasons that say nothing about the engine. I had edited such a line in the client (a count of keys) instead of asking why it was there.

On the list of deletions: "We're so far from settled numbers on things like combat numbers that this is 100% the right move", or "we'd be maintaining these tests for things that keep churning for years". Raising the world's `kFormat` stays, "as a necessary evil".

**How to apply:**
- Before writing a name from `assets/` in `src/`, stop: the engine passes a neutral fact (such as `for_bot`) and a script decides. If existing C++ has to follow a change to a script, that is a leak to remove, not to update.
- Game checks go in `checks/game/*.luau` (docs/checks.md). Add one only for a mistake nobody would notice by playing for a minute: machines that disagree, lost objects, saving, networking, dungeons that cannot be finished, rare faults. No check of numbers or of plain features. Say when a recorded checksum or picture was updated.
- They approved these steps: (1) `ersatsz-gamecheck`, and the goals work made clean, done the same day; (2) engine checks, the checksum and the pictures use small scripts of their own, and checks that do not earn their place go, **showing the user the list first** (done 2026-12-25: `checks/small_game`, chosen by `assets::use_game` and the client's `--game`); (3) the remaining game names out of `src`, and a lint rule that takes the names from `assets/kinds` (done the same day: `check_game_names`; the host only announces `site_placed` and `site_entrance_placed`, and `partition.luau` makes the site and bind point objects; `character`, `partition` and `portal` stay engine words, agreed by the user). The slot buttons in C++ and what `tools/measure` knows of locks and pits come later.

See [[no-development-gates-as-checks]], [[check-budget]], [[game-apart-from-netcode]], [[discuss-before-reworking]].
