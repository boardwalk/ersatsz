---
name: build-what-was-said
description: 2026-12-19 when the user has said where state lives or how something works, build that; do not swap in a cheaper arrangement and mention it afterwards
metadata:
  type: feedback
---

When the user has stated a design point in words (where something is stored, who owns it, when it is read), build that, even when another arrangement is less code. If the cheaper arrangement seems better, raise it before building, with its costs, not in the report afterwards.

**Why:** on 2026-12-19 the user said "a player logging out just makes the player thing inactive ... the player would be stored with the things it's holding and come back with them." I instead left an away character's things in the world's kept things, owned by its id, because it needed no hand-over, and noted the difference at the end of my report. The user: "why is a character's things being stored in the world record and does mean bringing up the world reads every single player's items? does that seem reasonable?" It was not: every player's items were read on opening the world, written on every keep, hashed every tick and sent to every joining client. I reworked it the same day ([[things-and-partitions]]).

**How to apply:** before departing from something the user said, check what the departure costs as the world grows (players ever, things at rest), and ask first. Flagging it afterwards is not enough. The reading that this is about scale as well as fidelity is mine.
