---
name: game-apart-from-netcode
description: 2026-12-18, the user wants what is specific to the game kept apart from the machinery that simulates and replicates; flag leaks in issues.md as they are found, restructure after the netcode steps
metadata:
  type: feedback
---

On 2026-12-18, agreeing to go on to step 5 (b) of [[play-modes-architecture]],
the user wrote that where gameplay-specific things are not abstracted
from "this infrastructure for simulating and replicating the simulation",
we should flag those: "Ideally, the core of this would only need to
assume a few things about the game design." Reading the code, they were
"not quite sure we have ... a clean cut interface", and said it is
something to "flag as issues as we go and maybe restructure or refactor
after we're done with this netcode stuff".

**Why:** the simulate-and-replicate core should stand on a few
assumptions about the game, so that game rules can change without
touching it.

**How to apply:** while building the netcode, keep new machinery from
reaching into game specifics where that is cheap (my reading), and
record every place where game rules and the machinery are mixed in
issues.md, under its own heading, rather than restructuring now. Propose
the restructuring once steps 5 to 7 are done; do not start it unasked.
See [[sim-architecture]] and [[discuss-before-reworking]].
