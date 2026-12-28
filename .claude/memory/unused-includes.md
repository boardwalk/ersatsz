---
name: unused-includes
description: "2026-12-28: lint reports includes that are not used, in .cpp files only; no full include-what-you-use; headers were cleaned once and are not linted, because that takes a run of its own"
metadata:
  type: feedback
---

`misc-include-cleaner` is on in `.clang-tidy` for unused includes only. Missing direct includes are not reported.

**Why:** the user finds include-what-you-use a bit much, but values a rule that is objective and linted over taste. The full rule would have added about 1,400 lines to 3,700. They agreed to the unused half on the condition that CI does not get slower: 0.4 s on 19 s for the `.cpp` files. clang-tidy only checks the file it is given, so headers need their own run, about 6 s here; they were cleaned by hand the same day and left out of lint.

**How to apply:** the scan sees only the Linux build. An include that only Windows, the Mac or the profiler needs goes inside that `#if`; one that lint is wrong about gets `// IWYU pragma: keep`, and a header that it always misjudges goes in `IgnoreHeaders`. An include can be the whole point of a file (`src/render/vma.cpp`): check that everything still links. See [[verifying-builds]], [[builds-on-request]].
