---
name: measuring-dungeons
description: "2026-12-25: instead of a story per dungeon, the user wants a tool that measures dungeons, then a new kind built from what it shows; choices count over a whole run, 5 seconds or more; variety interests them most; first part built as ersatsz-measure"
metadata:
  type: project
---

**The user, 2026-12-25,** turned down bandits, coffins and the dead: players would know the story the first or second time, "And then that's it"; "too top down and trying to tell a story rather than let the player have a story". No new assets unless something is really missing: "if it doesn't work with colored blocks, it might be a little better with assets, but not much better."

**Agreed instead, in this order:** a tool that measures dungeons; more room shapes and fragments; a new kind of dungeon beside the present ones, which stay to compare with. "as soon as you can measure something, you at least have something to work off of."

**Their steers on the measures:**
- A difference of 2 seconds is "basically none". Choices count over a whole run, in "larger chunks of routes", from about 5 seconds.
- The movement rules are "all open to change". The tool is to serve a loop: change the movement, measure, change the dungeons, measure.
- **Variety** interests them most. Visual variety needs a floor; gameplay variety ought to be high, and is about "the spread of risk versus reward for different strategies". Pushing a number for its own sake could give awkward dungeons.
- They expect combat to be the limit: halls are narrow, so there is only one way to fight. More rooms with trade-offs between ranged and melee are to come. Players they named: one who fires down on enemies from safety, one who goes straight in.

**Built the same day:** `tools/measure`, `ersatsz-measure` (docs/measuring-dungeons.md). First results, 100 seeds each: no crypt has a second way out (its plan is a tree apart from the barred tunnel); 24% of small dungeons do, and 7% one worth taking; falling into the pit costs at most 0.3 s; perfect play through a crypt is 78 s of running, not 7 minutes, because the fastest way enters 60% of the rooms and fights are not counted.

**Next:** visual variety, inside a dungeon and over ten in a row; then the new kind. See [[reasons-for-dungeons]], [[dungeon-generation]], [[keep-it-forgiving]], [[no-development-gates-as-checks]].
