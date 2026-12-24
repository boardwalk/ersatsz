---
name: profiling
description: 2026-12-21: Tracy 0.15.0 in a separate profile configuration (the user's choice after I said debug's CPU times are not honest); viewer from the AUR, pinned to its version; what is zoned, how to capture, and the first problem it is for (frame rate dropping at some viewpoints, thought to be GPU)
metadata:
  type: project
---

**The user's decisions, 2026-12-21:** a profiler, "both GPU and CPU", added together with its first use, "so we can see what use it is". The first problem: "some of our frame rates are much lower than I would expected with certain viewpoints", which they think is GPU load. They first leaned to Tracy compiled into debug only; when I said GPU times are honest in debug but CPU times are not (`-Og`, assertions, validation), they chose "a separate profile configuration". The viewer from Arch, "if it's compatible. I would prefer to not have to build some sort of GUI application. Separate from our own."

**Built:** Tracy is a Library in tools/libraries.py (0.15.0, `public/TracyClient.cpp`, `TRACY_VK_USE_SYMBOL_TABLE`), pinned to the AUR package `tracy` (0.15.0 when written; upstream already 0.15.1): the viewer and the library must match, so bump them together. Tracy is not in Arch's official repositories. The `profile` configuration is release flags plus `TRACY_ENABLE`, `TRACY_ONLY_LOCALHOST`, `TRACY_NO_BROADCAST` (checked: it listens on 127.0.0.1:8086 only); it is never packaged. Not on demand: data is kept from the start until a viewer or `tracy-capture` takes it (`TRACY_NO_EXIT=1` makes a short run wait for it).
- CPU zones: the client's frame (`events`, `ticks`, `telling the interface`, `drawing` with `interface`, `measuring`, `screenshot`, `recording`) and `FrameMark` at the end of each frame; the renderer's `waiting for the GPU`, `waiting for the screen`, `submitting`; every `work::Item` named by its kind (through Tracy's C interface in work.cpp, so `work.h` has no Tracy), `aside` jobs, threads named `work`.
- GPU zones (calibrated timestamps, `VK_EXT_calibrated_timestamps` enabled in profile builds only): per pane `seen through doorways` and `world`, inside each `solids`, `others`, `ground`, `whole` (or `cut into`, `from inside the ground`), `wires`, `doorways`; then `FSR 3`, `overlay`, `to the screen`. Tracy's context starts with a command pool of its own (it begins its command buffer twice).
- In debug and release every macro is nothing; lint sees the debug build, hence a NOLINT on `start_gpu_zones` and `[[maybe_unused]]` on `gpu_zones_`.

**Facts found on the way:** F12 saves a PNG on the main thread, so the marked frame itself takes about 250 ms: its own time is no measure of the viewpoint. The user's recording `2026-12-21-143939.rec` has marks at frames 11089 and 12916 (the log then said 11286 and 13113, numbering the session's frames; fixed to the recording's numbering). A headless replay draws only the last `kFramesGathered` (8) frames.

See [[frame-capture]], [[picture-pipeline]], [[cpu-decides-gpu-draws]].
