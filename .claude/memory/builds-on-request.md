---
name: builds-on-request
description: 2026-12-21 — CI builds Linux on every push; Windows and the Mac only when run by hand, added to the same release if the commit matches; the Linux build is the main one and is to be made faster next
metadata:
  type: project
---

Decided by the user on 2026-12-21: Linux is the main build and always runs; Windows and Mac are triggered by hand, and join the `latest` release when the commit is the same (`.forgejo/workflows/ci.yml`, `windows.yml`, `macos.yml`; `publish_release.py --add`, which fails if `latest` is of another commit).

**Why:** pushes took some 8.5 minutes for all three (Linux 3:55, then the Mac package about 4), annoying for small changes.

**How to apply:** do not put Windows or Mac work back into the push. Next is making the Linux job faster: about half its compiling is libraries that never change; installing LLVM and downloading take time too. Options given: ccache in a folder that outlives the job (prove first that it never reuses a stale `#embed`ded shader), and a CI image with the tools in it. A Mac or Windows break shows only when its build is run. See [[mac-build]], [[windows-build]].
