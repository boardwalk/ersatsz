---
name: issues-list
description: 2026-12-16: issues.md at the repo root is the running list of open issues; keep it current; creating documents the user asks for is fine
metadata:
  type: project
---

On 2026-12-16 the user asked for `issues.md` at the repo root as "a running list" of known problems, after I listed open issues that had only lived in memory notes and commit messages (some nowhere).

They also corrected me: the rule against creating planning documents unasked was never theirs. It came from my own defaults, so don't attribute it to them.

**Why:** open issues were scattered and some unrecorded (the placement cost growing with the number of sites was found only when asked for a status check).

**How to apply:** when a problem is found and not fixed at once, add it to `issues.md`; when one is fixed, take it out and say so in the commit. Give status checks from that file. See [[verifying-builds]] for the check times it cites, and [[world-as-pipeline]] for the work it belongs to.
