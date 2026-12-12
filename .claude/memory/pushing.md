---
name: pushing
description: The user pushes to the remote themselves; do not ask whether to push after committing
metadata:
  type: feedback
---

On 2026-12-12, after I had asked "Want me to push `main`?" at the end of two commits in a row, the user said: "You don't need to worry about pushing. I'll push when I need to push."

**Why:** they handle pushing on their own schedule; the repeated question was noise. They had already pushed the earlier commit without telling me.

**How to apply:** after a commit, say that it is committed and stop there. Do not offer or ask to push. Never push unless they ask. See [[work-on-main]].
