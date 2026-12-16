---
name: no-unused-support
description: "2026-12-16: once a choice is made, remove the alternative entirely; don't keep support for things not used in the near term"
metadata:
  node_type: memory
  type: feedback
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-16T19:18:59.619Z
---

When an option or variant loses out (e.g. turning doorways vs fixed-facing ones, see [[portals]]), remove it everywhere — model, sim, checks, test course, client — not just the switch that exposes it.

**Why:** the user said "I don't want to generally keep support for things that we are not going to use in any sort of near-term manner."

**How to apply:** after a comparison or trial is decided, offer the full removal by default, not a partial one. Comparison switches added to try something are temporary.
