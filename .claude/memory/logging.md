---
name: logging
description: 2026-12-20: the log (src/logging) is deliberately plain; the user's steers on what not to build, where it goes, and how I run the game without writing logs into their folder; 2026-12-21 flushed on a crash (src/fault), never line-buffered
metadata:
  type: project
---

Built 2026-12-20: `src/logging` (`logging::Tag`, `logging::log_error/log_warning/log_info/log_debug/log_trace` with `std::format` strings), every print in the game's own modules turned into a line, `ersatsz-loggingcheck`.

The user's steers, said 2026-12-20 after I listed a dozen things a log might need:

- "let's not do anything special for predicted ticks. we're assuming there would a problem with log spam an confusion before there is one."
- "i would keep it not fancy and parse the filter once on startup. so no atomic load is even needed." The filter is the environment's `ERSATSZ_LOG`, spelt as `RUST_LOG` is (`warn,net=debug`), read by the first tag made.
- "the output would just be a file with standard buffering. it should be written by default with the default filtering", which is info. "the logs would live in the share directory like replays": `logs/` in the game's own folder, a file a run named by when it began, the newest 20 kept.

**Why:** they want the plain thing first and problems met before they are solved. My reading: the same goes for the rest of my list (tick stamps, which side said a line, collapsing repeats, a window in the game, a crash dump, changing levels while running): none is built, and none should be proposed again without a problem in hand.

**How to apply:** new code says what it has to say with `logging::`, under a tag for its module (`const logging::Tag kLog("net");` in the file's unnamed namespace; dotted names, wider part first). The check programs and tools keep `printf` for their results. My additions beyond what was said, told to the user: an error line is written to the file at once; `--log FILE` and `--log -` (the terminal); without a window and not as a host the log stays on the terminal, so that `build.py check` and my own runs do not fill their folder; a run that fails says on the terminal where its log is; scripts' `print` goes to the log.

For my own runs (see [[verifying-builds]]): `--headless` keeps the log on the terminal; a host started without `--headless` writes to the game's own folder, so give it `--log FILE` or `--log -`, or set `HOME` and `XDG_DATA_HOME` to a scratch folder to try the default.

**2026-12-21, flushed on a crash:** the user, asking for crash handling: "if there's an opportunity to flush the log, before crashing, we can do that so it does end up in the log. I just didn't want to do line buffering, which would flush on every line... causing a hitch on the simulation thread is not great and causes every single client to resync if it's bad enough." So buffering stays as it is; `src/fault` calls `logging::flush()` (which gives the log's descriptor) when a fatal signal comes, then writes `crash:` lines and the trace straight to it with `write`. A failed `ERSATSZ_ASSERT` and an uncaught exception are logged as errors (which flush) and then `abort`, which comes to the same handler. `fault`'s tag is made when first wanted, not as a static, because the logging check depends on no tag being made before its main sets `ERSATSZ_LOG`; any module linked into the checks must do the same. Read a trace with `uv run tools/symbolize.py LOG [--program PROGRAM]`. See [[verifying-builds]].
