---
name: work-out-of-frames
description: 2026-12-20: src/work, one pool for work aside and one allowance a frame that jobs ask; the user's steers, what was taken from bzr, what a windowed run measured, and how to do one (not as a regular thing)
metadata:
  type: project
---

`src/work` (built 2026-12-20) keeps work from holding a frame up. The user asked for it before such work spread over several systems, "like the logging".

**What the user said**
- On my choice A (one pool, one queue of main-thread pieces run to an allowance): "A sounds roughly like my last project."
- On a longest-frame number in the readout: "longest frame tick sound interesting but not very actionable." What they accepted in its place is a log line that names the frame's number (to replay by) and what the frame was made of.
- After I read bzr's `FRAME_BUDGET.md` and proposed asking in place of queueing and an allowance sized from slack: "let's do it. one addition -- we should be able to so a real run with real gpu use in a window. -- we should just need to setup the environment to do so. I just don't wan to make it a regular thing because it's slow and disruptive."

**How it is built**
- `work::start_task(job)` gives a `work::Task<T>`: one pool, a thread fewer than the machine's processors. Letting go of a Task never begins a job not yet begun, and waits for one being done. That waiting is needed: a `world::Land` copy holds a raw pointer to its map, and `std::async`'s futures used to give the same guarantee by blocking in their destructors.
- `work::can_begin(kind)` / `work::ItemTimer` / `work::finish_frame(frame)`: jobs keep their own lists and ask before each main-thread item (bzr's shape, not a queue of closures). The allowance is the frame's period less the most the main thread worked in the last 8 frames, less 1 ms, between 0.5 and 8 ms. The first item of a frame always runs; a kind turned away 4 frames running gets one item whatever it costs.
- Unpaced (headless, the checks, a host with no window) every item may begin and callers wait for work aside, so pictures and checksums do not depend on timing.
- On it: land tiles (`view.land`), a site's meshes (`client.site`), the host's site search, the password proof, and the renderer's mesh uploads as a counted kind (`render.meshes`). Meshes are packed for the card aside too (`render::pack`). Left alone by agreement: the store's writer, the glyph makers.
- The log, tag `work`: at debug a line each 5 s with each kind's time; at info the longest frame if it was half as long again as the period and as the frames have been.
- Rule kept from the design talk: only what is seen is spread by the clock. What changes the simulation is made aside and put in at a tick the host chooses.

**Taken from bzr** (`/home/boardwalk/Code/bzr/FRAME_BUDGET.md`, `runtime/portable/renderer/scene/loading.h`, `walker.cpp`): one budget that is asked, sized from slack; the two escape rules; "no budget splits an item", so item size and moving work off the main thread matter more than the scheduler; the per-kind measure is what finds the fixes. Not taken: its fades and tunnel cases, a fixed enum of kinds, threads per system.

**Measured 2026-12-20** (release, this machine, bot in the world scene)
- Before: the tick that hears of a site took 110-190 ms (mesh making on the main thread).
- After, in a window: `client.site` 0.0 ms; the site's upload `render.meshes` 26 ms in one frame; a tile batch `view.land` under 1 ms plus `render.meshes` 5-9 ms (the renderer waits for the card to be idle). Both left in issues.md.
- `ersatsz-workcheck` checks the pool and the allowance's arithmetic only. Nothing checks the allowance under real pacing: headless does everything at once.

**A run in a window, by hand, not as a regular thing** (the user's condition: slow and disruptive, a window opens on their desktop)
- My shell has no display. The desktop is KWin on Wayland: `XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 SDL_VIDEODRIVER=wayland`.
- Keep everything out of the user's folders: `XDG_DATA_HOME=SCRATCH/data`, `--keep - --settings - --log SCRATCH/x.log --record SCRATCH/x.rec`. `--keep -` also means no account, so the bot needs no login.
- `ERSATSZ_LOG=info,work=debug`, `--scene world --bot` (no bot in the world since 2026-12-22: walk by hand), stopped with `timeout -s INT 160` (the bot's first new site comes at about 87 s).
- Both such runs came up at 50 ms a frame, waiting 49: the "flat 20 fps" issue, probably a window without focus. So they showed what frames are made of, not the 120 Hz pacing. A properly paced run needs the user to give the window focus, or that issue solved.
- Without opening anything on the desktop (worked 2026-12-23, real GPU, 60 Hz): `dbus-run-session -- bash SCRIPT`, where the script sets a scratch `XDG_RUNTIME_DIR` and `XDG_CONFIG_HOME`, starts `kwin_wayland --virtual --width 1280 --height 720 --socket NAME --no-lockscreen`, runs the game with `WAYLAND_DISPLAY=NAME` and the options above plus `--scene dungeon --bot --frames 1200`, then kills that KWin by its process id. There is no real input. Errors from xdg-desktop-portal are expected.
- Do one only when a change needs it, and say so first. That is for a window on the desktop.

Related: [[logging]], [[nothing-in-the-repo-from-testing]], [[frame-capture]], [[verifying-builds]].
