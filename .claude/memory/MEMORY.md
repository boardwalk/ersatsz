# Memory index

- [Project overview](project-overview.md) — ersatsz: custom C++ engine skeleton with CI; Godot prototype in git history only; per-machine memory setting
- [Engine direction](engine-direction.md) — decided 2026-12-11: bottom-up C++ engine, shared-input rollback, partitioned deterministic sim; uv + Ninja, pinned Clang, SDL3 from source; scripting is Luau, physics is Jolt
- [Simulation architecture](sim-architecture.md) — partitions as deterministic state machines, next-tick messages, inputs as the journal; one partition with a character controller exists, no messages yet
- [World coordinates](world-coordinates.md) — agreed and built 2026-12-11: 256 m sectors, 21 bits per axis in a 64-bit id, float offset, home at the midpoint, column partitions; half-metre grid of pieces (boxes, ramps), not blocks
- [Design direction](design-direction.md) — grid-aligned SM3DL-style platforming + forgiving hack-and-slash, seamless world, dungeon descents; the grid orients pieces, it does not define shapes; readability is a priority
- [Next directions](next-directions.md) — four directions floated 2026-12-11; enclosure done and committed 2026-12-12; user then leaned towards extreme render distance with LOD next, undecided when written
- [Seeing into spaces](seeing-into-spaces.md) — how dungeons are shown: cut the view against the declared boxes of the place looked into, rooms and the open air alike (stencil count + arithmetic in the shader); world is ordinary closed meshes; checked by `--viewcheck`; only the camera decides; full history, dead ends and the user's steers
- [User background](user-background.md) — experienced game dev, Rust and C++; wants code-first, bottom-up, step-by-step
- [Work on main](work-on-main.md) — commit on main; no feature branches unless told
- [Geometry constraints](geometry-constraints.md) — thousands of varied pieces, nothing pairwise, rendering must not depend on grid size or on exact joined-up surfaces
- [Easing library](easing-library.md) — src/ease: curves and followers for gradual change; unused since the dissolve went, kept by the user's decision; use and extend it, don't write one-off smoothing
- [CPU decides, GPU draws](cpu-decides-gpu-draws.md) — keep logic out of shaders unless truly per-pixel; GPU budget is reserved for distant world rendering
- [Checks at the end](checks-at-the-end.md) — no lint, format or full checks between iterations; run them once when the work is completely done
- [Discuss before reworking](discuss-before-reworking.md) — on design-shaping notes, reply with diagnosis, rules and choices, and wait for a steer before changing code
- [Keep it forgiving](keep-it-forgiving.md) — never override the user's tuning or tune harder; bot runs don't measure difficulty
- [Verifying builds](verifying-builds.md) — build.py commands, checksum and screenshot checks, what has run on which machine, how CI results reach me
- [Frame capture](frame-capture.md) — noted for later 2026-12-12: record what went into a frame so it replays exactly; camera-only, full state, or both is undecided
- [Landscape and far view](landscape-and-far-view.md) — 2026-12-12: terrain is full 3D, no heightfield; mild curve plus haze; planet size open; say "pieces", not "tiles"
