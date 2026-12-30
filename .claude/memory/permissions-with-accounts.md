---
name: permissions-with-accounts
description: 2026-12-18, the user wants who-may-do-what (flying on a server, and more) decided by flags on accounts once accounts exist, not before
metadata:
  type: project
---

On 2026-12-18 I raised that a client on another machine can still fly
and be put down anywhere, against the user's rule that a server takes no
character or world data from a client (see [[play-modes-architecture]]).
The user's answer: that is "essentially a permissioning question", to be
left "for now, and when we get to the point where we have an account
system and we have somewhere to put flags and we can flag certain
characters as things like admin, then that's where that would go. If a
player is flagged as admin, it would be able to fly. If it's not, it
would not be. That's just one example. I'm sure there will be other
things we need to access control."

**Why:** access control needs somewhere to keep flags, which accounts
give; flying is one case of a general need.

**How to apply:** do not special-case flying or other privileged asks
before accounts exist. When accounts are built, give them flags (admin at
least), check them where the host hears privileged asks, and expect more
such asks to come. The user said "characters" and "player" both; whether
a flag belongs to the account or the character is not settled: ask.

**Later the same day:** the user decided accounts are a username and a
password (see [[play-modes-architecture]], step 7 (b)), with flags
changed, and passwords reset, by the store tool: "probably all we need
for now". They agreed with flags living on the account (my proposal;
they did not object).

**2026-12-19, as built with accounts per seat:** the client in the host's own program is `trusted`: its players log in like anyone and play only their own accounts' characters, but may do everything (fly, be put somewhere) whatever their flags (no longer, see below), and are not counted wrong tries. That was my choice, reported to the user and not objected to; flags are asked of the account only for clients on other machines. A level on its own keeps no accounts, so anyone there may do anything. One account may be in twice at once, as two of its characters.

**2026-12-30:** what a flag allows in the game is decided by the character's script, which reads `account_flags`; the host only checks flags for server commands (see modes-and-commands).

**2026-12-27, only the flag counts:** the user decided to "never treat a local connection as an admin". Admin is "essentially a tool to cheat", players who play locally should not need it, and the shipped client gives no way to turn it on, which is fine. They are "wary of having special cases", and turned down my idea of making the first local account an admin. So `trusted` now only means that wrong passwords are not counted. The first admin of a world is made with `ersatsz-store account FOLDER NAME flag admin` while it is closed; after that `ersatsz-command` can do it ([[server-commands]]). A level that saves nothing has no accounts, and there everyone may still do anything. Checks make an admin with `checks/host/admin.h`.
