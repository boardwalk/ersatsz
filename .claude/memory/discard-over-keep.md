---
name: discard-over-keep
description: 2026-12-19 feedback — when a rework makes something marginal awkward to keep (a test of dubious value, a side use, a capability nobody asked for), propose removing it, not a mechanism to preserve it
metadata:
  type: feedback
---

When I laid out the recording rework on 2026-12-19, each of my three defaults kept something: device events in recordings so camera code could re-run, a new "script of device events" file so the hand-made split-screen render checks could survive, and so on. The user's reply: "I think you're preferring to keep things over discard things that are not that useful. to reiterate, I want to keep this recording stuff very simple. If it requires removing these wonky tests that we've created that are of dubious value, then we should just remove them."

**Why:** the user weighs simplicity and low upkeep above coverage of small corners. Their words on the camera: "such a small part of the code base that it is not really a consideration for testing with these recordings. The 99% of stuff that is outside of the camera ... is what we're trying to test."

**How to apply:** in a design reply, when a simpler design costs a check, an option or a side use of marginal value, make removal the recommended default and say what is lost in one line; do not invent a mechanism to keep it. Mine, not the user's words: this goes for my own verification conveniences too (hand-made recordings to drive things without a display). Related: [[no-unused-support]], [[check-budget]], [[no-development-gates-as-checks]].
