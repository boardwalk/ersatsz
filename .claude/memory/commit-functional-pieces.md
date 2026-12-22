---
name: commit-functional-pieces
description: commit only small but functional pieces of work; notes, memory and plan updates go in with the work they belong to, never as commits of their own
metadata:
  type: feedback
---

A commit is a small but functional piece of work. Updating notes, docs plans or memory is not one: fold such changes into the next commit of real work, or leave them uncommitted until there is one.

**Why:** on 2026-12-21 I committed a plan-note update, a memory note and a "why portals aren't on the map" note each on their own; the user said committing every small change is not appropriate.

**How to apply:** after a functional change, one commit with its code, checks, docs and memory together. A decision or note with no code change waits in the working tree. Related: [[work-on-main]], [[pushing]].
