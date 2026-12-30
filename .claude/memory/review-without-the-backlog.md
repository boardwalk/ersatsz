---
name: review-without-the-backlog
description: A review must not read issues.md or copy from it; compare with the list only afterwards, and keep what was already known apart
metadata:
  type: feedback
---

On 2026-12-29, half way through the big review's checklist, the user wished that issues.md had not been a source for it: "it's almost like cheating on your own homework". It made them groom the whole backlog that I had been "dumping things in", and "now that they're mixed in I don't know which you would have re-raised yourself".

**Why:** a review is worth something as a fresh look. In that one, every reviewer read issues.md first and was told to report a known problem only with something new, and I copied 43 open entries into the checklist myself. So whether a reviewer would have found those cannot be told any more.

**How to apply:** give reviewers the code, docs and decisions, but not issues.md. Compare with the list afterwards, and note which findings were already there. Never add entries of the list to a review's checklist. Also be sparing with what goes into issues.md in the first place ([[issues-list]]). See [[code-review]] for that review.
