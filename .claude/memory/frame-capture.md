---
name: frame-capture
description: "2026-12-16 the user decided: every play session is recorded automatically, so either of us can point at a recording instead of reproducing; built: windowed sessions recorded, --replay to play or draw frame N; only kept world plus per-frame input and ticks, by the user's steer"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-17T03:56:12.993Z
---

On 2026-12-12 the user asked me to note, as a task for later and not to build now, a way to record a frame so that it can be replayed.

**What the user said**
- The problem: several times during the dungeon view work they gave me a screenshot and I had to work out what was happening, which "seems a little bit unnecessary".
- It "would go along with the record and replay of whole sessions", but "probably also makes sense to have separate as a tool", so that "we can easily reproduce exactly what went into a frame".
- The danger they named: a frame is specific to a particular simulation state, "which might not be reproducible by itself".
- The counter-argument they named: most of the time a screenshot from a particular camera position is all that is needed, and the rest of the world's state is not.
- Undecided: "I don't know if we want both options or just one".

**Why:** diagnosing from pictures cost iterations. What I did instead each time is in [[verifying-builds]]: patch the stage to freeze the bot at a tick and set the camera by hand.

**How to apply:** do not start this unprompted. When it comes up, the choice to put to the user is camera-only capture against full-state capture, or both. Mine, not confirmed: have F12 write a small file beside the picture holding the scene, the camera and the tick, and add an option that draws a frame from such a file; treat full simulation state as part of session record and replay in [[sim-architecture]], where inputs are already the journal. See [[seeing-into-spaces]] for the work that prompted it.

**Decided 2026-12-16:** while chasing a one-frame black flicker when passing through a portal (camera step 7), the user said record and replay comes first: "it probably makes sense if every single play session is automatically recorded. So whenever I see something happen or you see something happen, we could just point at a recording and never have to try to reproduce it", and no more temporary patches to find bugs. They offered to stash the pending step 7 work if needed. Design proposed to them the same day.

**The user's steer on scope (2026-12-16):** do not record the command line, the build, the window size or the settings. "The goal here is to be able to show someone a situation as a one-off thing. We are not trying to compare builds. We are not trying to restore these anywhere." They would rather remove command line options than store them: "if differing command line options is a point of confusion, it means we messed up." Recording everything gives "a false sense of security".

**Built 2026-12-16 (uncommitted when written):** every windowed session goes to `~/.local/share/ersatsz/recordings/<date-time>.rec`, the newest 20 kept. A recording holds the kept world files at the start (places.txt, player-*.txt: the situation itself, so replay starts where play did) and, per frame, the keyboard, mouse and gamepad events and the tick count. Stages read held keys and pads only from events (`client::Devices`), never from SDL directly, so this stays enough. F12 marks the frame and prints its number; the title shows the frame. `--replay FILE` plays in a window; with `--headless --frames N --screenshot F` it draws frame N, using the user's settings and no bot. Replays keep their world in a temporary folder, never touching the real kept files. Use this instead of temporary patches to find a moment.

**First real use (2026-12-16):** the user's portal-flicker recording played the wrong scene at first, because the default scene is `dungeon` and they played `--scene world`; the tell was the replay's trail not matching the kept player-1.txt written at the end of the session. Diffing those two is a quick check that a replay follows the session. Finding the bad frame: draw every frame headless in parallel (`xargs -P 8`) and look for a jump in mean brightness (Pillow via `uv run --with pillow`; no ImageMagick here). Ticks per frame in a recording give the live frame rate: the user's sessions from 21:03 on 2026-12-16 ran at a flat 20 fps (3 ticks every frame, inside and outside alike), the ones before at a flat 60; the same recording replayed in a window here ran at 80–90 fps, sims cost 0.02 ms a tick. The user plays remotely from a Mac (KRDP until 21:02, then Sunshine/Moonlight; journalctl shows both), display 3024x1890@120 scale 2 then. Not explained when written; the user saw the same in bzr ("some sort of built-in frame rate limiting when the compositor ... didn't think a window was in focus, but not exactly one-to-one"). Since then the window title shows fps, drawing ms, and how much of it waited on the GPU fence and on the screen (acquire + present; `render::Waited`). Measured here: the world scene is GPU-bound at about 11 ms a frame at 2560x1440 (90 fps), the same under MESA_VK_WSI_PRESENT_MODE fifo, immediate and mailbox. To read the game's title without seeing the screen: load a KWin script over D-Bus (`qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript FILE NAME`, then `/Scripting/ScriptN org.kde.kwin.Script.run`) whose captionChanged handler `print`s, read it with `journalctl --user`, and unload it after; a windowed `--replay` is not recorded and leaves the kept world alone, but its window shows on the user's screen.

**Format 2 (2026-12-16, with drawing between ticks, see [[draw-between-ticks]]):** each frame also holds its length in seconds and how far between ticks it was drawn, so a frame replays exactly as seen at any rate; `--headless` without a replay runs one tick a frame drawn as that tick left it, so headless pictures did not change. Format 1 recordings (all those made before) are no longer read; to replay one, convert it outside the game by giving each frame ticks/60 seconds and 1 for between (a script for that, and one that spreads a recording over 120 Hz frames, were in the scratchpad as tov2.py and upsample.py).
