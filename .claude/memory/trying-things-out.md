---
name: trying-things-out
description: "2026-12-30: the test ground (`--scene made:testing`), with a stand for each thing to try; every new feature gets one; next, a command that sends any message to any object, through ersatsz-command and only for admins; no typing in the game"
metadata:
  type: project
---

The user asked for "a better way of testing changes like this", because seeing both sorts of dungeon exits took long and was up to chance. They chose the test ground first: kinds `test_ground`, `test_stands` and `signpost`, with the list in `assets/dungeon/stands.luau` (docs/running.md).

**How to apply:** add a stand with every feature that can be seen or played, and tell the user which one. Use it for frame strips too: a scratch copy of the assets whose `character.luau` puts itself at a stand and walks on. On its first day it showed two faults that bots walking straight through dungeons had not: the camera going past a portal beside the opening, and the client mixing up portals that lead to the same place.

**Admin commands, later:** I proposed a line to type in the game. The user: "skip a pop-up command line for now. I would just rather not be typing things in. We could have something very generic where we can just send an arbitrary message to an arbitrary object. Through the CLI command we have, if the user has admin, obviously." So one command for `ersatsz-command`, no command per feature, and nothing in the interface. A game played alone cannot be reached by it ([[server-commands]]).

See [[portals]], [[engine-and-game]].
