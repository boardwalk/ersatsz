---
name: check-budget
description: 2026-12-15: no check may take more than 10 seconds; checks are unit tests or single-frame pictures, not bot walks; plans and lock graphs checked before geometry
metadata:
  type: feedback
---

On 2026-12-15 the user stopped a timing run I had set going for 20 minutes: "No check should take more than 10 seconds." Long runs as a habit (sanitiser runs, lint of everything, 80k-frame bot runs) are unwanted. A git hook is acceptable only if strictly time-limited, about 10 s, and whether checks are needed at all is to be discussed rather than assumed.

What a check should be, as they put it:
- Anything that can be a unit test (plain C++, no GPU, no extra libraries, no unguided walk towards a goal) should be one.
- Rendering a single frame and comparing it with a screenshot committed to source control is fine.
- Dungeon keys and locks are checked as a graph on the plan, before any geometry, not by walking a bot round the built dungeon; a mission planner will come later.
- Time each group and avoid "overly iterative" testing: many seeds or many searches where one or a few show the point.

**Why:** checks built up unchecked and got expensive (headless runs capped at render rate, bot walks of minutes), slowing every iteration.

**How to apply:** before adding or running a check, know its wall time; keep any one under 10 s and a whole suite in seconds. Put limits (`timeout`) on any exploratory run of my own. Share expensive setup (one site search) between checks. Still run them only at the end, per [[checks-at-the-end]]; see [[verifying-builds]] for times.
