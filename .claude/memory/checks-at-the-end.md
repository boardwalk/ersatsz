---
name: checks-at-the-end
description: While iterating with the user, do not run lint, format or the full check suites after each change; run them once when the work is completely done (said 2026-12-12)
metadata:
  type: feedback
---

On 2026-12-12, in the middle of iterating on how rooms are shown, the user wrote: "Please don't run linting and formatting and other checking until we're completely done. It's a bit of a waste of time."

**Why:** during back-and-forth iteration each round of lint, format, three-configuration checks and renderer comparisons takes minutes and delays the thing they are waiting to try.

**How to apply:** while a piece of work is still going back and forth, just build and, where it helps, look at the specific thing changed. Run lint, format, `build.py check` and the rest once, when the user says the work is done or asks to commit. My reading: a targeted reproduction to confirm a fix is still fine, since that is diagnosis, not routine checking. See [[verifying-builds]] for what the full set is.
