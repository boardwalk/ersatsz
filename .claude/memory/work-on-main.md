---
name: work-on-main
description: "Commit directly to the main branch; don't create feature branches unless the user says so"
metadata:
  node_type: memory
  type: feedback
  originSessionId: f446dbee-1b87-437f-95c8-2c104afaecdd
  modified: 2026-12-08T01:49:28.166Z
---

Work and commit on `main` unless the user says otherwise for a specific piece of work.

**Why:** solo prototype; the user moved work back off a `graybox` feature branch I had created by default (2026-12-07).
**How to apply:** don't branch before committing in this repo. Still only commit when asked. See [[project-overview]].

Past exception: the interface toolkit's 5-step plan was built on an `interface` branch at the user's request (2026-12-17), with commits at natural points and one review of the whole branch at the end. It was fast-forwarded into main the same day, so the exception is over and work is back on main. If the user asks for a branch for a plan again, that pattern worked: commit as you go, review at the end, merge when they say so. See [[interface-toolkit]].
