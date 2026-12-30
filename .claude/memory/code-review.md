---
name: code-review
description: Closed 2026-12-29. The review of all code on 2026-12-28, its checklist in a private Claude Doc with ticks, how its items are numbered, and where the evidence lies
metadata:
  type: project
---

On 2026-12-28 the user asked for a review of everything (quality, performance, security, players) with a checklist of every possible fix, to tick and hand back. It read commit `398b6ab`. 371 items, 309 tidy-ups.

- The checklist: https://claude.ai/artifact/EDuD1s8q4nJ5FKuiR2z2E3 ("ersatsz code review", private). The user ticks and comments there; read it before starting on fixes.
- Items are numbered by area: NET, DATA, SIM, SCRIPT, HOST, LAND, VIEW, DRAW, CLIENT, UI, BASE, CHECK, BUILD, DOCS.
- The evidence is in `/home/boardwalk/.claude/projects/-home-boardwalk-Code-ersatsz/review-2026-12-28/`: `items.json` (each item with `num`, `ids`, `places`, `fix`, `reason`, `measurement`), `review.json` (all findings, refuted ones too, the verdict on each entry of issues.md, the tidy-ups), `tests` (programs that send damaged messages), `measuring`, `patches` (a tried fix for SIM-3).

**Why:** the numbers are how the user will ask for fixes, also in later sessions.

**How to apply:** look an item up in `items.json` and check it against the present code first, since fixes move lines. Items marked "needs your decision" are talked through before building ([[discuss-before-reworking]]). Tidy-ups were not verified by a second reader. One subject was not reviewed as such: a client against a hostile server.

**After each fix:** update the document too, which the user asked for so as not to go over anything twice: "Done:" in the item's title and the commit in its text, and a new text for other items that the fix changes. Ticks are the user's requests, so leave them alone.

**Settled so far:** 2026-12-29 DATA-2 the other way: the program ends when the store fails, instead of writing again. That also settles DATA-12, CHECK-19 and the first half of DATA-13, and leaves nothing of HOST-7 but telling the player why. HOST-16 still matters for a crash between its two writes. DATA-4 no longer needs to keep failed changes.

2026-12-29, all that was ticked on the first tab: DATA-1, NET-1, NET-2, NET-3 (2 requests a tick, not 8: each costs about 1.3 ms, mostly waiting for the disk), HOST-1, SIM-1, SIM-2 (only by taking `getmetatable` away), LAND-1, SIM-3, DRAW-1, DRAW-2, BUILD-1, BUILD-2, DATA-3, CLIENT-2, SCRIPT-1, CHECK-1. Still to try on real Windows: minimising the window (DRAW-1), and playing a world as a user with an accent in the name (BUILD-1).

Later the same day NET-29, by compressing a large message as a whole before it is cut into packets. Packets of ticks stay as they are, by the user's choice. NET-12 is left: too much traffic for everyone.

2026-12-29, the Network tab: NET-4 to NET-11, NET-13, NET-14, NET-16, NET-17, NET-19 to NET-28 then NET-15 and NET-18, and NET-22: the limit is 128 clients. Ticks with everyone in one spot, before and after NET-15: 64 clients 4.2 and 2.1 ms, 128 16.2 and 5.7, 200 43.6 and 11.5 (`measuring/crowd_transport.cpp`). NET-32, sending on several threads, is left for a higher limit; of 11.5 ms, sending is 5.7.

2026-12-29, the Saved data tab, all of it (DATA-1 to DATA-23). A world now has its host's secret key in it (`world/host_key`, format 40), an account always has a password, and `identity.key` is only this machine's own. The user also wants new passwords to be strong enough, "based on entropy rather than silly rules": built the same day, with accounts made by a command (see [[server-commands]]).

2026-12-29, the simulation half of the Simulation and scripts tab: SIM-4 to SIM-14, SIM-16, SIM-18, SIM-21 to SIM-23, and SCRIPT-6 (the user: "standing on the head of a baddie is fine"). SIM-6 as written made characters in exactly the same place slide off together at 44 m/s, so those now ignore each other until one steps away. Not ticked: SIM-15, SIM-17, SIM-20, SCRIPT-3, SCRIPT-9.

2026-12-29, the scripts half of that tab: SCRIPT-2, 4, 5, 7, 8, 10 to 13, 16 and 17. Asked by the user in comments, one scheduling mechanism for kinds that wait (SCRIPT-12), and no cost for finding scripts that never end (SCRIPT-14: "I don't really want to pay anything for this"). SCRIPT-14 is built as they proposed, as a watchdog on a thread (`src/script/watchdog.h`), with no measurable cost. For scheduling, a waiting object costs 0.1 to 0.3 microseconds a tick (measured 2026-12-29), so the user agreed to small shared Luau functions and nothing in the engine: `made.is_next_due` (SCRIPT-15) and `timing.is_time_for`, built the same day. An engine mechanism would pay off only with thousands of waiting objects near players.

2026-12-29, the last fixes: the Host items that the user ticked (HOST-2 to 6, 9, 11 to 14, 19, 21 to 29), then CLIENT-3, 5, 7, 8, 10, 13, UI-1 to 4, UI-6 and BUILD-6. The user on saving: once a minute is enough, not at every place someone enters.

**Closed 2026-12-29, agreed with the user:** there was too much of it, and a new review would always find more. All that is not done was dropped on purpose and not moved to issues.md. Do not bring items back from the document or `items.json` unless the user asks.

Of the 309 tidy-ups, the user wanted only the dead code deleted (2026-12-29), though I also offered small bugs filed there and wrong entries in issues.md.

**The user's view of who to protect (2026-12-29):** wary of complexity that only protects the game from itself. Open which modes ship: local play, an official server, servers run by players. Fixes that protect a server are wanted in any case. Those that only protect a client from its server (CLIENT-1, not ticked) wait until players may run servers, which would need a review of its own.

**Rejected by the user:** SIM-19 (2026-12-29), taken out of the document; see [[keep-physics-open]]. It is still in `items.json`, so do not bring it back from there.

Later on 2026-12-29 the user asked for whatever in the review makes the code smaller, "appropriately shared code", and it was built: HOST-33, 37, 41, VIEW-6, 8 (walls and squares), 10, DRAW-24, 25, LAND-3, 14, BUILD-28, 30, CLIENT-54, 55, 56 (without moving the replay), CHECK-25, UI-27, BASE-12. Left out: VIEW-9, since only two mesh makers remain. LAND-15 (rivers and lakes) and HOST-38 (only the outside of distant places) were offered as separate decisions and not chosen.

**How to apply:** the user likes changes that end up as net less code; say how many lines a cleanup really saved.
