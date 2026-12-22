---
name: sanitizers-on-request
description: 2026-12-17 the user decided asan (and tsan) run only when someone asks; CI and my end-of-step checks build and run debug and release only
metadata:
  type: feedback
---

The user, 2026-12-17, when the asan check went to 13.9 s (FSR 3's headless runs draw 8 frames): "Running tests under ASAN regularly seems a little paranoid. I wouldn't be against running nothing under asan, nor even building the variant, unless someone actually asks for it."

**Why:** the sanitizer runs cost time on every push and found nothing the debug and release checks did not; the user values fast checks (see [[check-budget]]).

**How to apply:** CI runs `build.py check` in debug and release only. Don't build or run `--config asan` or `--config tsan` at the end of a step unless the user asks, or a bug looks like memory or a data race. The configurations stay in `build.py`; don't remove them. See [[verifying-builds]], [[checks-at-the-end]].

2026-12-22, asked for after a question about globals: a tsan run of `build.py check` (19 s) and of a server, a joined client and a client alone with bots (45 s) found nothing. Settings, bindings and `src/work`'s allowance are the main thread's alone, held to by `fault::on_main_thread()` in debug builds; clang-tidy refuses writable globals.
