---
name: assets-and-downloads
description: 2026-12-21: how the game finds its files (src/assets), what a package carries, and the user's decisions on generated and big assets: the game downloads big ones itself, with an existing library, not over our transport; the split of cheap and expensive assets waits
metadata:
  type: project
---

**The user's decisions, 2026-12-21:**
- Expensive assets are built by hand; most others will be cheap, made by a command-line step of the build. "we are simply not far enough to really know what the distribution between cheap and expensive will be": no design for that until there is more to work with, and nothing put in ahead of use (their example: a noise cloud texture made in Python, but the sky is not drawn yet).
- "I would very much prefer not to have large assets in the CI package", and not a separate assets package to combine with it either.
- The game downloads big assets itself: "This feels like a semi-solved problem we shouldn't re-implement ourselves." Not from the host over our own transport: a player may play alone with no server (solo play is an open question, not to be ruled out), and "downloading over our own transport risks being too slow because it wasn't designed to download assets. And I don't want to optimize our transport for transfer speed." They asked about zsync; which library is undecided (see below).

**Built 2026-12-21 (their yes to my steps 1 to 3):** `assets::find(name)` (src/assets) gives the first `assets/NAME` from the program's own folder up through the folders it is in (`/proc/self/exe`; `_NSGetExecutablePath` on macOS, untried), so a package finds them beside the program, a build program in `build/<config>/bin` finds `build/<config>/assets` (for generated ones, none yet) before the repository's `assets/`, and nothing hangs on the folder it is run from. The client's map and interface, the kinds (`game::kinds()`), and the land and interface checks use it; luaucheck still reads `assets/interface` from the repository, being a tool of the source. `build.py`'s `SHIPPED_ASSETS` is the one list of what a package carries (the Luau scripts); the map is deliberately not in it. Checked: an unpacked package with the map copied in runs the world scene and the menu from another folder.

**Facts for the decision:** the kept map is `ersatsz-mapgen --seed 1 --across 4096` (not the default 1024); 211 s on 32 threads in release, and it came out byte for byte the same as the LFS copy after six commits to the generator's code. 165 MB raw, 51 MB gzip, 41 MB zstd -19. CI's checkout fetches no LFS, so CI has only the pointer. Host and client compare only the build and the seed, not the map (raised with the user, unanswered).

See [[world-storage-direction]] (map compression inevitable) and [[python-dependencies]].
