---
name: camera-rework
description: 2026-12-16: the camera is being rebuilt from bzr's world rig with live settings; decisions, order, and progress (step 1, settings, built)
metadata:
  type: project
---

The plan, with all 28 keep-or-drop points, the defaults and the order, is `docs/camera.md` at the repo root. Source: [[bzr-camera-source]]. It comes before portal step 3 ([[portals]]), which needs a camera that can line up through a doorway.

The user's decisions on 2026-12-16:
- All 28 points as I proposed them (keep the world rig, settle, slope tilt, outdoor framings, spring into `src/ease`, the frame-rate check; drop the drone rig, the tow, the shoulder, scaling, wall pulling, bzr's own game glue).
- Settings file in Luau (`settings.luau`), not JSON.
- Keep bzr's closer camera (about 3 m behind, 10 degrees down) for dungeons too, replacing the 19 m high orbit.
- Walls: "not sure how long keeping the camera outside of walls is going to survive", so what bzr does for walls is written down in `docs/camera.md` (Walls) well enough to rebuild, rather than ported now.

**Why:** a seamless walk through a portal needs a camera that can go through the doorway; the user also wanted live tuning without restarting.

**How to apply:** follow `docs/camera.md`'s order, one commit per step, the user playing between. Settings are client-only and never reach the simulation; the user's tuning constants stay constants.

Progress: step 1 built 2026-12-16 (uncommitted when written): `src/settings` (Luau file, linked declarations so static settings cannot throw, mutable state the reader changes), `ersatsz-settingscheck` (14 checks, 0.25 s, in `build.py check`), the client's `--settings FILE|-` (default `settings.luau` in SDL's pref folder, none with `--headless`), and the old orbit camera's mouse, stick and wheel speeds as a `camera` section.

Step 2 built 2026-12-16 (uncommitted when written): `ease::Spring` (critically damped, exact with the target moving in a straight line over a step; the overshooting version left out, since only the dropped drone used it). A frame-rate check program was built and then removed at the user's word (see [[no-development-gates-as-checks]]); point 24 in docs/camera.md now says not taken. Measured once: the spring is within 0.9 mm of 1200 frames a second at 30, where `ease::settle` per frame is 9.5 cm off. The program is kept only in the session scratchpad.

Step 3 built 2026-12-16 (uncommitted when written; step 2's spring goes in the same commit): `client::FollowCamera` in src/client/camera.{h,cpp}, settings sections `camera` and `camera_follow` (degrees in the file), pivot 1.3 m, the wheel's zoom a factor of the framings with limits on the walking distance (0.75 to 7.5 m), swing on middle mouse or right stick click. Flying keeps `OrbitCamera` (`flying_camera_`). Portal crossing cuts until step 7. Reference pictures dungeon, land and doorway updated. Checks: debug 8.5 s, release 7.9 s.

User steers after first play, 2026-12-16: framings moved out (walk 4 m, run 5 m, wheel 1 to 15 m); mouse turning on the right button, held and hidden while dragged, with a plain right click (under 0.3 s, under 4 px) swinging behind, so the left button stays free for the game; middle click dropped. R now takes the character back to its start (the random jump was removed: everything is flat, and it saved players in the middle of nowhere).

Step 4 built 2026-12-16 (uncommitted when written): settling in behind inside `FollowCamera::settle` (bzr's Settle, no tilt), `client::Steering` keeping the push's way across the ground (keys and left stick; not while flying), `--camera` pins the camera until the player turns it (so the doorway picture did not change). A scratch run (not kept) showed a push held right runs straight with steering, and circles at about 30 degrees a second without it. Only the dungeon reference picture changed.

Step 4 committed as 26bc844. Step 5 built 2026-12-16 (uncommitted when written): `FollowCamera::tilt`, `sim::CharacterView::ground_up` (reported only; checksums unchanged). Dungeon and land reference pictures changed.

Step 5 committed as 2fd45ea. Step 6 built 2026-12-16 (uncommitted when written): outdoor framings in `framing()` in camera.cpp, outdoors = `!here_`, distances 5.0/6.5 m (bzr's ratios on the user's 4/5; flagged to the user, alternative was the user's 4/5 outdoors with bzr's 3/3.8 indoors). Only the land picture changed.

Step 6 committed as df38964 (the user chose to keep the field of view as built: one fixed top-to-bottom angle, Hor+, outdoor widening added in degrees to it). Step 7 (portal step 3) built 2026-12-16 (uncommitted when written); see [[portals]].

**Walls built 2026-12-21** (commit 610deb5): bzr's sweep and look-ahead, as `docs/camera.md` Walls says; settings `wall_room`, `wall_ease`, `wall_release`, `wall_ahead` in the camera section; `sim::Simulation::clear_along` sweeps a ball against still bodies; `ease::Shortfall` is bzr's Reach. Done so that the cut view could go.

**Fixed 2026-12-21, after the user felt the camera yank when jumping between pillars:** the sweep had gone from the pivot (feet + 1.3 m) to the eye, but the camera aims at a point that trails the character on springs and sits above the pivot, so a camera pulled in close turned by up to 85 degrees. Now it sweeps pivot to aim, then along the aim-to-eye line, like bzr's shoulder: it never turns for a wall. Measured on `--scene made` with a throwaway patch: 291 of 5,500 frames over 10 degrees before, none after.


**Fixed again 2026-12-21 (dc9c95f), after the user saw a full-wall frame twice:** sweeping by way of the trailing aim was wrong (bzr's shoulder is fixed to the character; our aim trails a metre on a spring), so the line to it clipped corners and the camera came in onto the character or faced away into the wall. Now a spring arm: sweep straight from the pivot to the wanted eye, the held camera keeps the wanted direction, and `shot().aim` is the point that way nearest the wanted aim, at least 0.5 m ahead. A wall right behind the character brought the camera in onto it; the user chose (2026-12-21) to raise the camera and fade the character, not slide along the wall (which turns it): built in cdcc9f7, settings wall_rise_* in the camera section, fade in the stage's `shown_from`. A pillar that cuts in all at once still brings the camera in for about a sixth of a second while it rises; the fade covers that.

How to check a camera change against the user's recordings (bots never get the aim into a wall): a throwaway harness in the stage's replay branch that turns `camera_` each tick by `look()` to the recorded look's yaw and pitch (when eye and aim are over 1 m apart), runs `follow_character`, and draws `camera_.shot()` in `seen()`; it reproduced both reports on the old code. Replays move the character without a cut, so the camera springs after it from far off there; ignore those stretches. The stage's frame count runs behind `--frames` (by 83, 149 and 348 frames in the three recordings).

**Walls change only the distance, agreed 2026-12-26.** The same morning I had given the camera weight (a ball that slid along walls, rose, and turned the view to the character). The user: "very disorienting and almost like it'll make me seasick", "feels like a Dutch angle type of thing", and they held the stick all the time to keep it off walls. The cause, which they agreed with: the view did not do what they steered (up to 49 degrees off). Removed, back to bzr's straight line; also the rising at walls, which tilted the view unasked. **Never turn, tilt or shift the view because of a wall**, and measure "view against what the player asked" before speed. The gentle looking ahead (0.5 s, 0.3 s) is ours; numbers in `docs/camera.md` Walls. The user after playing it: "way, way better". They then asked for bzr's indoor distances (3 and 3.8 m, were 4 and 5; outdoors stays 5 and 6.5), "distance might be the final tweak". Offered, not asked for: a view over the head when the camera is right at the character.

**Towing** stays, built the same day (the camera turns because the character pulls it, like a trailer). Alone it lost sight of where the player goes too often, so the timed turn stays as a helper (`settle` 0.8 s, `settle_most` 90; were 0.25 and 150). Judged by [[camera-benchmark]]. The user expects to tune "how fast the camera comes around when going around corners".

To measure: replay the user's recordings with a hook in the replay branch of `Seat::finish_tick` that runs the real camera on each tick, with the recorded yaw, and logs eye and aim. A recording that has gone its own way (made by other scripts) is no use. Then draw the worst moments; numbers alone hid two faults (the character out of the picture, half a second of wall). The angles the player asked for are in the recorded input (the control `camera`: yaw and pitch in half turns). Replays made with an older build drift apart after a while; stop where the recorded aim leaves the character. Test portals with a live bot run (`--bot --scene made`, two crossings in 7,000 frames), not with old recordings.
