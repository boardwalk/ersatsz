# The camera

The camera is based on the one in bzr (`/home/boardwalk/Code/bzr`: `runtime/portable/camera_rig.h`, `camera_world.h` and `camera.cpp`, and the branch `outdoor-camera` for the indoor and outdoor framing). It uses a settings system like bzr's, so that it can be tuned while the game runs. This was agreed on 2026-12-16, and everything below is built.

bzr's `CAMERA.md` describes how that camera was made, with measurements and failed attempts. Its tables of defaults are out of date. This camera started from the defaults in the code on bzr's `main`.

## The change

The old camera was 19 m away and looked down at about 46 degrees. The new one uses bzr's framing: a few metres behind the player, slightly above, looking down 10 degrees. Dungeons use it too. It is a starting point for tuning.

## What was taken from bzr

The camera's movement (`camera_rig.h`, `camera_world.h`):

| Part | Taken? |
|---|---|
| Critically damped spring, set by its half-life, and exact for a goal that moves in a straight line during a frame | Yes, as `ease::Spring`. The version that overshoots was left out, because only the drone used it. |
| Moving in for walls, and looking ahead for them | Yes, looking further ahead and coming in more gently. See Walls. |
| The drone (dead zones, lookahead, overshoot, pull-back, dip on landing, tow) | No. It is the old part of bzr's camera. |
| The world rig: one framing for walking and one for running, blended by speed, on one spring | Yes |
| A camera beside the shoulder | No. bzr's default is straight behind. |
| Lengths that scale with the player's size | No |
| Zooming with the wheel, by a share of the distance | Yes |
| Turning behind the player by itself, and returning to the normal pitch | Yes, with a change. See Turning by itself. |
| Tilting with the slope of the ground | Yes |
| Framing that is further out, lower and wider outdoors | Yes. Outdoors means that the camera's focus is in none of a dungeon's spaces. |

Its connection to the game (`camera.cpp`), where only the ideas were taken:

| Part | Taken? |
|---|---|
| Own yaw, pitch and distance, with limits | Yes |
| Mouse look with an exact angle for each pixel | Yes |
| Right stick with speed, curve, dead zone and inversion, and 0.6 of the speed up and down | Yes |
| A reset that swings the camera behind the player, at the starting distance and pitch | Yes |
| Cuts, where the camera jumps instead of moving | Yes, for our own cases: the start, a character that is put somewhere else, and `--camera`. Going through a portal is not a cut. |
| Speed averaged over half a second | No. It hid the steps of bzr's animations. We use the simulation's speed. |
| Detecting a turn on the spot from the direction that the player faces | Yes |
| Wall sweeps by cell, the classic camera, first person, looking down, the map, the radar, the game's camera keys | No |
| The path log, `camera-path.csv` | Not until there is something to measure |
| Scripts that turn the camera | No. `--camera` places it. |

Controls, checks and settings:

- **Steady steering:** taken. The left stick keeps its direction on the ground while the camera turns by itself, until the stick moves by more than 25 degrees. Without this, holding the stick to one side makes the character run in a spiral. Since 2026-12-24 the character's script does this (`assets/kinds/character.luau`), from the camera's yaw and the player's own turning, which the client sends with the input. The angle is no longer a setting.
- **Steering with keys, and walking with a slight push:** not taken. Neither was autorun, but since 2026-12-30 a sprint goes on without the stick. It turns with the player's own turning of the camera, and not when the camera turns by itself.
- **The frame-rate check:** not taken. It compared the camera's path at 30, 60, 144 and 240 frames a second with 1200, and allowed a difference of 1 cm and 0.1 degrees. It was useful while bzr's rig was being built. Here the same comparison was made once, by hand.
- **Settings:** taken, for the client only (see [settings.md](settings.md)). The file is a Luau table instead of JSON. bzr's settings editor was not taken.

Nothing that affects the simulation may be a setting, because every machine must compute the same. Some tuning also stays in the code, such as the haze and the planet's size.

## Defaults

These come from bzr's `main`, and from `outdoor-camera` for outdoors. The user moved the outdoor distances further out. The indoor ones were 4 and 5 m until 2026-12-26.

| | |
|---|---|
| Start | 10 degrees down, at the distance of the framing. Swings back there with a half-life of 0.15 s. |
| Limits | Pitch from -30 to 80 degrees. Walking distance from 1 to 15 m (bzr: 0.75 to 7.5). |
| Mouse | 0.1 degrees a pixel |
| Right stick | 150 degrees a second, curve 1.8, not inverted |
| Wheel | 0.15 of the distance for each notch |
| Walking | 3.0 m away, as in bzr, aimed 0.25 m above the followed point |
| Running | 3.8 m away, as in bzr, aimed 0.3 m above. Starts at 3.3 m/s, complete at 6.0 m/s. |
| Blend | Half-life 0.4 s |
| Follow | Half-life 0.15 s across the ground, 0.2 s up and down |
| Turning by itself | Towed by the character, on a string as long as the camera's distance. Besides that, it turns behind the character with a half-life of 0.8 s, at most 90 degrees a second (bzr: 0.25 s and 150, without towing). Both start 0.5 s after the player last turned the camera. If the character runs within 10 degrees of straight at the camera, the second starts after 0.6 s of that. The pitch returns with a half-life of 0.5 s. |
| Slope | 0.6 degrees for each degree of slope, at most 25, half-life 0.3 s |
| Walking outdoors | 5.0 m away (bzr: 3.8), aimed 0.45 m above, 3 degrees lower, 3 degrees wider |
| Running outdoors | 6.5 m away (bzr: 5.0), aimed 0.55 m above, 5 degrees lower, 6 degrees wider |
| Going outdoors, indoors | Half-life 1.5 s, 0.3 s |

Three numbers were adapted:

- bzr follows a point 1.5 m up a character of about 1.8 m. Our character is 1.6 m tall, so the point is about 1.3 m up.
- The running framing is complete at 6.0 m/s, which is our running speed. The character only walks when the stick is pushed part of the way.
- bzr starts at 4 m with limits of 1 to 10 m, but those numbers only scale the wheel, and the camera is never that far away. Here the wheel scales the framing directly, starting from 1, and the limits are for the walking distance.

## How it works

**Mouse and buttons.** Holding the right mouse button turns the camera. The mouse is hidden and held in place meanwhile, so the edge of the screen does not stop it. The left button is free for the game. A short right click, or a click of the right stick, swings the camera behind the character.

**The measure.** Someone who only uses the left stick must be able to play without ever turning the camera. So the camera is judged by its own turning: the player sees where they are going, and the picture stays calm.

**Towing.** Since 2026-12-26 the character pulls the camera round like a trailer. When the character turns to the side, the camera stays almost in its place and turns, instead of swinging around the character with the room sweeping past. This alone is too slow, above all when the character runs towards the camera, so a gentle version of the turning below helps. Measured on 23 minutes of the user's play, with only the camera's own turning:

| | Timed turning only (before) | Towing only | Both (now) |
|---|---|---|---|
| Faster than 8 m/s | 15.6 times a minute | 6.9 | 7.9 |
| Running over 60 degrees off the view | 9% of the time | 28% | 12% |
| Left of a right-angle turn after 0.8 s | 7 degrees | 48 | 25 |

**Turning by itself.** Once the camera starts to turn behind the character, it always finishes, including the pitch, even if the character stops. In bzr, only turns on the spot finish. If the character stops before the turn starts, the camera stays where the player put it (changed on 2026-12-17). The camera uses the direction that the character faces, which the simulation changes immediately with the input. A camera placed by `--camera` does not turn by itself until the player turns it, so that a picture shows what was asked for.

**Slope.** The simulation reports the slope of the ground under the character, the same one that it uses for walking up ramps. Ground that is too steep to stand on counts as level. Reporting it does not change the simulation.

**Outdoors.** The camera is outdoors if the point that it looks at is in no room. A cut checks this first, so a start in a room uses the indoor framing. "Wider" is added to the vertical field of view.

## Portals

When the character is about to go through a doorway, within the next 1.5 s at its current speed, the camera lines up with it. It moves straight behind the way through, with a half-life of 0.15 s, and its pitch keeps the eye within 1 m of the height of the doorway's middle. It lines up with the direction of the doorway and not with a line through its middle. So if the character enters off the middle, the camera goes through at the same distance from the middle, and stays inside the opening.

The character goes through first. The camera is still on its own side then, and goes through the doorway by itself, whatever the character does next: its eye is pulled straight through the opening to a place 1 m past it, with a half-life of 0.35 s, and crosses when it is within 0.2 m of the doorway. From 4 to 5 m away, it takes about half a second. After that it returns to its usual place behind the character, with a half-life of 0.4 s. If the eye is not in front of the opening yet, it goes there first. The view keeps its direction meanwhile. While the eye is on its way, walls do not hold it.

Since 2026-12-30 a portal can have any orientation:

- **The picture never jumps.** The camera comes out turned in the same way as everything else, even upside down. Its yaw follows that, and whatever yaw and pitch cannot express is kept as a tilt of the whole view around the character. The tilt goes away with a half-life of 0.25 s (`portal_level`).
- **A hole is not lined up with.** If the way through goes up or down by more than 45 degrees, the camera keeps its yaw and looks into the hole, once the character falls. It comes out looking the way out. The player's stick follows the same turn from the moment that the character is through.
- **The camera has to go through the opening,** and not only past the doorway's plane beside it. If it is already beyond the plane when the character goes through, as under a portal that hangs overhead, there is nothing to go through, and it follows at once.
- **The client finds the portal** by moving the character back through each one. Several can lead to the same place, so it takes the one with the shortest step.

Before 2026-12-26, the camera waited until the character had pulled it through, or until it lost sight of the character. If the character stopped right after the doorway and then walked back at the exit, neither happened, and the camera stayed behind for good.

While the camera is behind, it keeps the space that it was in. The point that it looks at can be past the doorway and in the ground, which would otherwise count as another place.

The client works out by itself which portal the character went through, so the simulation did not change. While the character is in a doorway, a copy of it is drawn on the other side, and the doorway hides the part that has gone through. The view through a doorway starts at its near face, not its middle, so that everything inside the doorway is visible on one side. A camera placed by `--camera` does not line up.

One test by hand, walking straight in at 0, 0.6 and 0.9 m off the middle: the eye went through the opening every time, 2.47 m up.

## Walls

**A wall changes only the camera's distance, never the direction of the view.** The camera is always on the straight line from the character to where it wants to be. So the character keeps its place in the picture, and the view turns exactly as the player turns it. This is bzr's rule, and that of most games of this kind. `Seat::move_camera` measures the walls, and `FollowCamera::keep_out_of_walls` sets the distance with `ease::ReachLimiter`. The settings start with `wall_`.

- **The line.** A ball of 0.3 m (`wall_room`) is swept from the followed point on the character, 1.3 m up, to the wanted position. It starts where the player is drawn, not where they are simulated, or the camera would shake at the tick rate next to a wall.
- **In and out.** If a wall is suddenly in the way, the camera is in front of it at once. It goes back out with a half-life of 0.4 s (`wall_release`).
- **Looking ahead.** The same line is measured from where the character will be in 0.5 s (`wall_ahead`), and the camera comes in for what it finds with a half-life of 0.3 s (`wall_ease`). A character that runs into a wall is about to turn, so then it does not look ahead.
- **Fading.** The character fades out when the camera is within 0.5 m of it, and is invisible within 0.1 m, so that the camera never shows it from inside. Its shadow stays. With the character right at a wall, the camera is at its head for a large part of a turn around it.

The looking ahead is gentle because most of its warnings are false: the character turns, or just misses the wall. In bzr it is 0.25 s ahead, with a half-life of 0.1 s, which made more quick moves than it prevented. Measured on 12 minutes of the user's running on 2026-12-26, at 4 and 5 m indoors except in the last row:

| | Faster than 12 m/s, times a minute | Over 0.3 m closer than walls need |
|---|---|---|
| No looking ahead | 13.7 | 26% of the time |
| bzr's: 0.25 s and 0.1 s | 17.7 | 41% |
| 0.5 s and 0.1 s | 23.7 | 53% |
| 0.5 s and 0.3 s | 12.6 | 43% |
| Now: the same, at 3 and 3.8 m indoors | 10.0 | 33% |

Coming in only as fast as needed, from several moments ahead, was also tried. It was no better than this and needed more code.

**The ball with weight** was tried on 2026-12-26 and removed the same day. The camera was a ball on a spring that slid along walls, rose over the character, and turned the view to keep the character in the picture. It moved more slowly, but made the user feel seasick. When they stood at a wall and turned the camera, the view was up to 49 degrees from where they had steered, turned by itself at up to 180 degrees a second and tilted at up to 130, and the character slid out of the picture. The speed of the camera had been measured, but not if the view did what the player asked.

Measurements in bzr:

- Including the camera's own turning in the prediction was wrong. Two of three warnings were false, because a turning camera usually stops or turns back before it reaches the wall. It also brought the camera too close: the player said that it felt like being inside the character's head.
- The prediction must stop if the followed point itself is heading into a wall, because the player will turn.
- A distance that was learned from how narrow a place is was tried and removed. It kept changing between close and far.

## Steps

Each step was one commit, and was played before the next: the settings, the spring, the world rig, turning by itself, the slope, outdoors, and portals.
