---
name: no-guards-before-release
description: "2026-12-24: do not build or maintain protection against problems that only a released game has, such as mismatched builds; when a chore is a burden, propose dropping it before automating it"
metadata:
  type: feedback
---

The game will not be released soon. Do not add machinery, or keep up chores, that guard against what only happens with released builds, and do not add guards to debug tools such as recordings.

**Why:** the user asked whether the build number could come from the source, to reduce work. I built a hash of the source and of the scripts, a build number in recordings with warnings, and checks for it. They had it reverted: "We're protecting from a problem that doesn't actually exist", "I think we just need to stop doing the wasted work rather than do something fancy that we're going to have to pay with every build".

**How to apply:** when something is a burden, first ask whether it can simply stop, and offer that before a way to automate it. `session::kBuild` stays as it is until release, and recordings have no version. See [[no-data-compatibility]], [[no-unused-support]], [[discard-over-keep]].
