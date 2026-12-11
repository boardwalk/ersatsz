# Memory index

- [Project overview](project-overview.md) — ersatsz: custom C++ engine skeleton with CI; Godot prototype in git history only; per-machine memory setting
- [Engine direction](engine-direction.md) — decided 2026-12-11: bottom-up C++ engine, shared-input rollback, partitioned deterministic sim; uv + Ninja, pinned Clang, SDL3 from source; scripting is Luau, physics is Jolt
- [Simulation architecture](sim-architecture.md) — agreed in outline: partitions as deterministic state machines, next-tick messages, inputs as the journal; not built yet
- [Design direction](design-direction.md) — grid-aligned SM3DL-style platforming + forgiving hack-and-slash, seamless world, dungeon descents; readability is a priority
- [User background](user-background.md) — experienced game dev, Rust and C++; wants code-first, bottom-up, step-by-step
- [Work on main](work-on-main.md) — commit on main; no feature branches unless told
- [Keep it forgiving](keep-it-forgiving.md) — never override the user's tuning or tune harder; bot runs don't measure difficulty
- [Verifying builds](verifying-builds.md) — build.py commands, checksum and screenshot checks, what has run on which machine, how CI results reach me
