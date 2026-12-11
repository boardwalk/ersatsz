---
name: keep-it-forgiving
description: Do not tune ersatsz harder or override the user's tuning values; bot results are not evidence of difficulty
metadata:
  type: feedback
---

Leave the user's tuning values alone and lean forgiving whenever I have to pick a number myself.

**Why:** on 2026-12-11 the user said "You keep making this harder than it should be" and "I'm not a robot and this game isn't supposed to be annoying to play." The trigger: they had set the player's `max_health` to 50, and I overrode it to 5 in the descent level, then called the level "probably too easy" because a scripted bot cleared it taking 6 hits. That bot reads enemy positions from the game and aims and times every swing perfectly, so it says nothing about how hard the game is for a person. This was the third time in two days: they had already steered me off precision combat and asked for knockback and hit-interruption to be removed.

**How to apply:**
- Never change a value the user set, including through a per-level override. If a new system seems to need a different value, say so and leave it.
- Scale knobs I add to the user's existing values (for example the flask heals a share of max health) instead of assuming my own baseline.
- Use scripted bots to prove that mechanics work (gates open, coins bank, death resets). Do not report their results as a difficulty reading, and do not recommend making things harder on that basis.
- Difficulty is the user's call from playing. See [[design-direction]] and [[headless-test-harness]].
