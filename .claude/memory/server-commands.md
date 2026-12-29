---
name: server-commands
description: "2026-12-27: ersatsz-command logs in to a running server and sends any command as a value in our text notation; commands are structs on the host (src/game/commands.h), admins only; the tick rate is a fact of the world; the trigger file is gone; all three steps built"
metadata:
  type: project
---

Agreed with the user 2026-12-27. They wanted "some sort of generic pipe that lets someone communicate with a running server", and proposed "a command line client that can connect to a server authenticate as an account and send commands", with the server checking the admin flag. The store tool stays for worlds that are closed, and for making the first admin. The store is never shared with a running host, because the host works in memory.

**The design they accepted:** the client logs in but never joins as a character. It sends a command and prints the answer. First this was to be plain words; the user then asked for it to be generic enough "that we don't have to change it later", with "our existing cbor text format", so a command is any value, as in `["set_tick_rate", {"per_second": 30}]`. The host has the list of commands, with one admin check in front of all, and the tool knows none of them, so a new command does not change it.

**The tick rate is a fact of the world** (the user's words: "It seems to be a world fact"): saved beside the world's time, 60 for a new world, and the setting `host.tick_rate` goes. World time is then counted from the tick and time of the last change of rate, and no longer the tick divided by the rate. A change of rate is a change at a tick, like that of scripts, but needs no wait. It raises `kFormat`.

**A game played alone stays unreachable** (the user decided): it does not listen. To change its tick rate, use the store tool while it is closed, or host on localhost and use the client. "Either is a fairly reasonable ask for something that we're not going to do very often."

**The trigger file `assets/reload` is removed**, also for games played alone.

**The tool uses the logins that the game remembers** (the user, 2026-12-27): "you'd need to log in with the client and save your information before using the tool", "similar to how Steam does it", and "I think I prefer to not take anything on standard in". Copying a proof by hand is possible but not supported. What the game and the tool share for this is in `src/user` (the user's folder, `logins.txt`, `hosts.txt`). To try it in a scratch folder, set `XDG_DATA_HOME`; a headless client does not save logins.

**Who may create accounts** (settled 2026-12-29, replacing "left open on purpose" of 2026-12-27): the user wanted "to get rid of automatic account creation". Accounts are made by the commands `create_account` and `set_password`, where the server gets the plain password over the encrypted connection, checks its strength ("based on entropy rather than silly rules": zxcvbn, ten million guesses), hashes it and saves the account. Later a web API uses this for real players, with the flag `accounts`, which allows only these two commands. A login still sends only a proof. They also accepted that the player whose own program runs the world can make accounts on the login page; everyone else needs one made for them. The page asks only to confirm the name; instead of typing the password twice there is a box "Show password" (the user's choice, 2026-12-29; not chosen then: ticking "Remember me" by default in one's own world, and going straight to the characters with one saved login). `ersatsz-command` reads a command from standard input when it is `-`, for passwords, which the user agreed to despite the earlier wish for nothing on standard input.

**Steps, a commit each:** (1) the store tool refuses to write while a host has the world open: built 2026-12-27; at the user's asking the lock is inside `store::Store::open_to_write`, "so if we ever have a new tool, there's no forgetting to lock", and `open` gives a `const Store`; (2) the tick rate in the world, changed live inside the host: built 2026-12-27; (3) the client `ersatsz-command` (tools/command), with `set_tick_rate`, `set_flag`, `remove_flag`, `reload_scripts` and `list_commands`: built 2026-12-27, see docs/commands.md.

See [[tick-rate]], [[live-scripts]], [[permissions-with-accounts]].
