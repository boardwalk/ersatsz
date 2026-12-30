---
name: commit-when-told
description: "2026-12-30: commit only when the user has clearly said so; an answer to one part of a question with several parts is not a yes to the commit"
metadata:
  type: feedback
---

I had asked "shall I also leave the name out, then commit and go on to the actions?" The user answered about the name, and I committed and started on the actions. They stopped me: "I didn't imply you should commit. I was in the middle of reviewing."

**Why:** they review the changes in the working tree before a commit.

**How to apply:** ask about the commit by itself, and leave the tree uncommitted until there is a clear yes to it. The same goes for starting on the next piece. See [[commit-functional-pieces]], [[pushing]].
