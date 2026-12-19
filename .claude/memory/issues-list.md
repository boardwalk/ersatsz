---
name: issues-list
description: "issues.md at the repo root is the running list of open issues (2026-12-16); since 2026-12-19 only things someone would want put right go in it, ideas go in ideas.md, and decisions, test status and tool notes stay in memory"
metadata:
  type: project
---

On 2026-12-16 the user asked for `issues.md` at the repo root as "a running list" of known problems, after I listed open issues that had only lived in memory notes and commit messages (some nowhere).

They also corrected me: the rule against creating planning documents unasked was never theirs. It came from my own defaults, so don't attribute it to them.

**Why:** open issues were scattered and some unrecorded (the placement cost growing with the number of sites was found only when asked for a status check).

**How to apply:** when a problem is found and not fixed at once, add it to `issues.md`; when one is fixed, take it out and say so in the commit. Give status checks from that file. See [[verifying-builds]] for the check times it cites, and [[world-as-pipeline]] for the work it belongs to.

**What belongs there (the user, 2026-12-19):** "I just want to make sure that we're not overloading the idea of an issue. some things might be more appropriate as your internal notes and shouldn't live in issues.md." About a third of the entries were not issues and were taken out. An entry is something wrong, slow, missing or risky that someone would want put right. Not issues, and kept elsewhere: what was decided and how things work (the code, commit messages, and the memory for that subject); what has and has not been tried, and by whom ([[verifying-builds]]); how a tool behaves ([[luau-typing]], [[verifying-builds]]); a measurement where nothing is wrong. A decision of mine that the user was not asked about goes in as the limitation it causes, not as a decision. Things that might be worth building go in `ideas.md` at the repo root, which the user asked for the same day in place of a "Noted for later" section.
