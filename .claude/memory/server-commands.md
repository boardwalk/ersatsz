---
name: server-commands
description: "2026-12-27: agreed: a command-line client that logs in to a running server and sends commands, the tick rate as a fact of the world changed live, the trigger file removed; three steps, steps 1 and 2 built (the store tool respects the lock; the tick rate in the world)"
metadata:
  type: project
---

Agreed with the user 2026-12-27. They wanted "some sort of generic pipe that lets someone communicate with a running server", and proposed "a command line client that can connect to a server authenticate as an account and send commands", with the server checking the admin flag. The store tool stays for worlds that are closed, and for making the first admin. The store is never shared with a running host, because the host works in memory.

**The design they accepted:** the client logs in but never joins as a character. It sends a command as plain words and prints the answer. The host has the list of commands, with one admin check in front of all, and the tool knows none of them, so a new command does not change it.

**The tick rate is a fact of the world** (the user's words: "It seems to be a world fact"): saved beside the world's time, 60 for a new world, and the setting `host.tick_rate` goes. World time is then counted from the tick and time of the last change of rate, and no longer the tick divided by the rate. A change of rate is a change at a tick, like that of scripts, but needs no wait. It raises `kFormat`.

**A game played alone stays unreachable** (the user decided): it does not listen. To change its tick rate, use the store tool while it is closed, or host on localhost and use the client. "Either is a fairly reasonable ask for something that we're not going to do very often."

**The trigger file `assets/reload` is removed** once the client has `reload`, also for games played alone.

**Steps, a commit each:** (1) the store tool refuses to write while a host has the world open: built 2026-12-27; at the user's asking the lock is inside `store::Store::open_to_write`, "so if we ever have a new tool, there's no forgetting to lock", and `open` gives a `const Store`; (2) the tick rate in the world, changed live inside the host: built 2026-12-27; (3) the client, with `tick-rate`, the flags of accounts and `reload`.

See [[tick-rate]], [[live-scripts]], [[permissions-with-accounts]].
