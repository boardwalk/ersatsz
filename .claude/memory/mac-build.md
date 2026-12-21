---
name: mac-build
description: 2026-12-21 — the user definitely wants a Mac build, possibly soon; don't leave Mac debt for the end; they can make a Mac environment available on request
metadata:
  type: project
---

Said by the user on 2026-12-21: "definitely want a Mac build, even if we're not actively working on it right now. We may very soon. I don't want to leave it until the end and have a lot of debt there." And: "If you need something a Mac environment, I can make one available. But if it's basically the same method that bzr used, then it will work."

**Why:** leaving portability to the end piles up debt.

**How to apply:** when choosing Vulkan features, libraries or system calls, check they exist on the Mac. bzr's Mac build runs on KosmicKrisp (Mesa's Vulkan over Metal), which has multi-draw indirect and indirect draw counts (bzr commit 404bedaf2 requires both). Where something cannot be checked from here, say so and ask for the Mac environment rather than guess. The code already has macOS branches for the program's own path, the cache folder and libcurl's name ([[assets-and-downloads]]).
