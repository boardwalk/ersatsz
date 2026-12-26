---
name: measuring-dungeons
description: "2026-12-25: instead of a story per dungeon, the user wants a tool that measures dungeons, then a new kind built from what it shows; choices count over a whole run, 5 seconds or more; variety interests them most; built as ersatsz-measure; with a web page of pictures to compare before and after"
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

**Visual variety, built the same day** (`tools/measure/looks.*`): compares what is seen from all over each room; found the shared designs by itself. Rooms that look new, first to tenth dungeon in a row: small 66%, 21%, 5%, then about 0 to 6%; crypts 40%, 2%, 2%, 0%. About half the walking is in passages.

**The user on the numbers:** likes them, but wants a way to see how dungeons perform, "much like taking before and after screenshots when doing rendering work": a heat map of paths, or visual variety from different points, and others not thought of yet.

**Pictures, agreed and built the same day** (`tools/measure/page.*`, `--page FILE`, `--before FILE`): one web page with paths, newness, measures, and before and after for the same seeds. Danger and openness were proposed as later layers. To look at a page by hand: `firefox --headless --no-remote --profile <scratch folder> --screenshot`; the part after `#` picks what is shown (`kind=crypt&layer=later&seed=3`).

**Then:** the new kind of dungeon, built, played and removed ([[stacked-dungeons]]). Dungeon design is tabled since 2026-12-25, and the tool stays, without pits. See [[reasons-for-dungeons]], [[dungeon-generation]], [[keep-it-forgiving]], [[no-development-gates-as-checks]].

**Why it matters (the user, 2026-12-25):** "one limit here is my stamina in testing these things. This is probably part of the reason why I wanted a way to objectively measure these things. And so we'll probably need to keep pushing on with the measuring tool and make it as useful as we can."

**Tasks and pull, built the same day:** the list of tasks to get out, and what the hurried player skips. It agreed with them: all 100 chasms had the same list, and 45% of the rooms were skipped, most with nothing to take. With the new goals: six lists, 33%. Next: a bot that fights in the real simulation, and sameness between dungeons.

**How to apply:** find what can be found without them first, and ask them to play only what the tool cannot judge, a few seeds at a time. Their verdicts are the test of the tool: it missed that every dungeon has the same goal and that they go straight for it (see [[stacked-dungeons]]).
