# The camera

The camera is being rebuilt from the one in bzr (`/home/boardwalk/Code/bzr`,
`runtime/portable/camera_rig.h`, `camera_world.h` and `camera.cpp`, with the
inside and outside framing from its branch `outdoor-camera`), with bzr's
settings system brought over to tune it while the game runs. Agreed
2026-12-16. Portal step 3, where the camera lines up through a doorway and
crosses on its own, comes after it.

bzr's `CAMERA.md` tells how that camera came to be, with what was measured
and what was tried and taken out. Its tables of defaults are out of date: the
defaults in its code, on `main`, are the current ones, and they are what this
camera starts from.

## What changes

The camera comes in from 19 m out, looking down at about 46 degrees, to bzr's
framing: about 3 m behind the player, a little above, looking down 10
degrees. Kept for dungeons too; it is a starting point to tune from.

What the camera sees still depends only on the camera, the view is still cut
where something is between the camera and the place looked into, and the
camera may still go into the ground.

## Taken, and not

From the motion (`camera_rig.h`, `camera_world.h`):

1. The critically damped spring, given by its half-life, exact over a frame
   with its goal moving in a straight line: taken, into `src/ease`, beside
   `settle` (`ease::Spring`). Its version that overshoots is not: only the
   drone's overshoot used it.
2. Pulling in for walls, and looking ahead for them: taken on 2026-12-21,
   to take the cut view out; see Walls.
3. The drone rig (dead zones, lookahead, overshoot, pull-back, the dip on
   landing): not taken. It is the old part of bzr's camera.
4. The drone's tow: not taken.
5. The world rig, a framing for walking and one for running blended by speed,
   followed by one spring: taken.
6. The shoulder, the camera off to one side: not taken; bzr's default is
   straight behind.
7. Lengths scaled by the player's size: not taken.
8. Nearer and farther by the wheel, as a share of the distance: taken.
9. Settling in behind the player by itself (after a delay, unless they run
   towards it, turning round after a while all the same, no faster than a
   most, a turn on the spot finished), and the pitch settling back: taken.
   Changed on 2026-12-17: every settle that begins is finished, all the way
   round and back to its pitch, even if the character stops (bzr finishes
   only one that a turn on the spot began). Stopping before one begins
   still leaves the camera where the player put it.
10. Tilting with the slope of the ground: taken.
11. Further out, lower and wider outdoors, eased out on stepping outside and
    in on stepping in: taken. Outdoors is where the camera's focus is in none
    of a dungeon's declared spaces.

From what connects it to the game (`camera.cpp`), the ideas but not the
code:

12. Its own yaw, pitch and distance, kept within limits: taken.
13. Mouse look by an exact angle for each pixel: taken.
14. The right stick: its speed, its curve, its dead zone, inverted or not,
    up and down at 0.6 of the speed: taken.
15. A reset that swings it back behind the player, to the start distance
    and pitch: taken.
16. Cuts, frames the camera jumps to rather than moves to: taken, with
    ersatsz's own list: the start, the character put down somewhere else,
    flying begun or ended, a camera placed by `--camera`. Going through a
    portal is not a cut.
17. The speed averaged over half a second of where the player is drawn: not
    taken. It made up for the steps of bzr's animations; the simulation's
    speed is used.
18. Telling a turn on the spot from the way the player faces: taken.
19. bzr's own: wall sweeps, cells, handing over to the classic camera, first
    person, looking down, the map, the radar, the game's camera keys: not
    taken.
20. The path log, `camera-path.csv`: not taken for now, until there is
    something to measure.
21. Scripts turning the camera: not taken; `--camera` places it.

From the controls:

22. The left stick keeping its way across the ground while the camera turns
    by itself, taken afresh after a large swing: taken. Without it, holding
    the stick to one side runs a spiral.
23. bzr's autorun, steering by keys, walking below a push: not taken.

Checks:

24. The frame-rate check, the rig run along a made path at 30, 60, 144 and
    240 frames a second against 1200, agreeing within a centimetre and a
    tenth of a degree: not taken. It was a measure for while bzr's rig was
    being built, and as a check kept for good it would only ever fail where
    someone was already looking. While the rig is built here, the same
    comparison is run once, by hand, and not kept.

Settings:

25. The settings system: taken, for the client only. Every setting declared
    once where it is used, with its range and what it does; the file written
    afresh at start with every setting described and those at their default
    commented out; read again whenever it changes; a section's count of
    changes for whatever keeps a value; settings that wait for the next
    start; a wrong value reported and the one in force kept.
26. The file is a Luau table, `settings.luau`, not JSON.
27. bzr's editor for the settings: not taken.
28. Settings are true or false, a number within a range, or one of a set of
    names; text only when something needs it.

Nothing that changes how the simulation goes is a setting, so that every
machine still steps the same; tuning that is written into the code, such as
the haze and the planet's size, stays there.

## Defaults

bzr's code on `main`, and its branch `outdoor-camera` for outdoors:

| | |
|---|---|
| Start | 10 degrees down, at the framings' own distances; swung back to it with a half-life of 0.15 s |
| Limits | pitch from 30 below to 80 above; walking 1 to 15 m out (bzr's 0.75 to 7.5, moved out at the user's word) |
| Mouse | 0.1 degrees a pixel |
| Right stick | 150 degrees a second, curve 1.8, not inverted |
| Wheel | 0.15 of the distance a notch |
| Walking | 4.0 m out (bzr's 3.0, moved out at the user's word), aimed 0.25 m above the pivot |
| Running | 5.0 m out (bzr's 3.8), aimed 0.3 m above; from 3.3 m/s, wholly at 6.0 |
| Blend | half-life 0.4 s |
| Follow | half-life 0.15 s across, 0.2 s up and down |
| Settle | half-life 0.25 s, 0.5 s after the player last turned it, unless running within 10 degrees of straight at it, round all the same after 0.6 s, at most 150 degrees a second; pitch back by half-life 0.5 s |
| Slope | 0.6 degrees for a degree, at most 25, half-life 0.3 s |
| Outdoors walking | 5.0 m out (bzr's 3.8, kept in proportion to the walking 4.0), aimed 0.45 m above, 3 degrees lower, 3 wider |
| Outdoors running | 6.5 m out (bzr's 5.0, kept in proportion to the running 5.0), aimed 0.55 m above, 5 degrees lower, 6 wider |
| Outdoors | out by half-life 1.5 s, in by 0.3 s |

Two do not carry over as numbers. bzr's pivot is 1.5 m up a character of
about 1.8 m; ersatsz's character is 1.6 m tall, so the pivot is about 1.3 m
up. The running framing is wholly in at 6.0 m/s, which is ersatsz's running
speed; ersatsz has no walking speed but for the stick pushed part way.

One is put another way. bzr starts the camera 4 m out and limits it to 1 to
10 m, but the camera is never that far: the 4 m only scales the wheel, so
that at the start the walking framing is its own 3 m. Here the wheel scales
the framings directly, 1 at the start, and the limits are on how far out the
walking framing is taken: 0.75 to 7.5 m, the same as bzr's, before they were
moved out.

As built in step 3: the camera steps with the simulation's ticks, so it moves
the same whatever the frame rate. The right mouse button held turns it (the
left is kept free for the game); a click of it, shorter than 0.3 s and moved
less than 4 pixels, or the right stick clicked in, swings it back behind the
character. While the right button is held, the mouse is held and hidden, so
the edge of the screen does not stop it. Flying keeps the orbit camera, taking
the follow camera's yaw and pitch on taking off and giving its yaw back on
putting down.

As built in step 4: settling in behind is bzr's `Settle` without the tilt
for the slope (step 5), in the camera_follow section, with the table's
defaults. Which way the character goes is the way it faces, which the
simulation turns at once to the way it is pushed. The keys and the left
stick together keep their way across the ground (the camera section's
`steer_again`, 25 degrees); flying they do not, since the flying camera
never turns by itself. A camera placed by `--camera` stays as placed, not
settling, until the player turns it, so that a picture shows what was
asked for.

As built in step 5: the tilt is bzr's, in the camera_follow section (`slope`,
`slope_most`, `slope_ease`). The simulation now gives, with the character
for drawing, the way up of the ground it stands on, the same that it walks
up ramps by; ground too steep to stand on counts as level. That is only
reported, and does not change how the simulation goes.

As built in step 6: the outdoor framings are bzr's, in the camera_follow
section, their distances kept in proportion to the indoor ones as moved out.
Outdoors is where the camera looks into no room (the place the view is cut
for is none); a cut works out that place first, so that a start in a room is
framed for the room. "Wider" is added to how far the camera sees from top to
bottom; bzr added it to the game's field of view.

As built in step 7, portal step 3: heading into a doorway (going through it
within the next 1.5 s, going as it goes), the character takes the camera
with it: the camera eases round to straight behind the way through, with a
half-life of 0.15 s, and its pitch is held so that its eye is between 0.5
and 2.5 m above the doorway's foot. Straight behind, rather than on the line
from the doorway through the character, so that coming in off the middle
it comes through as far off the middle as the character, within the hole.
The character goes through first. The camera stays on its side, following
the character carried back through the portal, for as long as it sees the
character through the doorway; it is carried over, all of it turned as the
portal turns, when its eye goes through the hole, or at once, wherever it
is, when it no longer sees the character through the doorway (the character
turning off along the far side, say). While it is left behind, the place it
looks into stays the one it was in: the point it looks at, the character
carried back, can be past the doorway, in the ground, which, while there was
a view from inside the ground, made the camera take itself for buried and
draw the land's underside dark. Which portal was gone through the
client works out for itself; the simulation is unchanged. While the
character is in a doorway, a copy of it is drawn on the other side, and the
doorway hides what has gone through: what is seen through a doorway now
starts at the doorway's near face, not its middle, so that nothing in the
doorway shows on neither side. A camera placed by `--camera` does not line
up. Measured once, by hand: walking straight in, on the middle and 0.6 and
0.9 m off it, the eye went through the hole each time, 2.47 m up.

## Walls

Taken on 2026-12-21, to take the cut view out: with nothing cut away from
the view, the camera has to stay out of walls. As bzr does it,
and as built here (`FollowCamera::hold`, `ease::ReachLimiter`,
`sim::Simulation::clear_along`, the stage's `keep_camera_out`), with the
settings `wall_room`, `wall_ease`, `wall_release` and `wall_ahead` in the
camera section. The sweep goes straight from the point on the character
the camera follows, 1.3 m up, to where the camera would be, and the camera
is brought in along that line still looking the way it would, as a spring
arm does: a wall never turns it, and it never looks at a point behind it.
What it looks at, which says which place it is looking into, is the point
along that way nearest where it would aim, and at least 0.5 m ahead.

Two ways that went wrong first, both of them by looking at the point the
camera aims at, which trails the character by a metre or more on a
spring. Swept from the character and turned to keep aiming at that point,
a camera brought in close swung about when jumping between pillars. Swept
by way of that point, as bzr goes by way of its shoulder (which is fixed
to the character, not trailing), the short line to it clipped corners the
character had just come past, when the camera's own line was clear: the
camera was brought in onto the character, or faced back away from it into
the wall, for a quarter of a second; running the camera again over the
recordings, it swung round by more than 130 degrees in a frame in all
three. It is not made while the camera is left behind at a portal.

With a wall close behind the character, its line has no room, and the
camera would come in onto the character. So it rises: of its pitch and up
to 45 degrees more (`wall_rise_most`) by fives, the least that has 1.5 m of
room out from the character (`wall_rise_room`), or the most room there is;
eased up by half-life 0.15 s and back down by 0.6 s (`wall_rise_ease`,
`wall_rise_release`), and on top of the player's pitch, so that with the
wall gone it is where they put it. A wall that cuts in all at once, as a
pillar beside a jump, still brings the camera in at once while it rises,
for about a sixth of a second; and the character fades from sight as the
camera comes within half a metre of it, gone within a tenth, its shadow
staying, so that it is never seen from inside. On bot runs the camera rose
in 50 frames of 12,000 in the made dungeon and in none in the other. There is no shoulder
here.

- **The sweep.** A sphere of 0.3 m is swept from the pivot out to where the
  camera is wanted; where it stops is as far out as the walls let the camera
  be. Here that is a Jolt shape cast against the still bodies. The sweep
  starts from where the player is drawn, not where they are simulated, or the
  camera shakes at the tick rate against a wall.
- **Easing it, as a shortfall.** `camera_rig::Reach`, some thirty lines with
  no game code: how far short of where it is wanted the walls hold the
  camera. A wall that cuts in takes the camera in at once, or the camera
  would see through it; the release spring (half-life 0.4 s) lets it back out
  as the wall lets go. Kept as a shortfall, not a distance, so that with
  nothing in the way the camera is exactly where the rig put it.
- **Looking ahead.** A second sweep, the pivot carried on 0.25 s at the speed
  it moved over the last frame and the camera keeping its place beside it;
  how far short that would hold the camera is eased in by half-life 0.1 s,
  so the camera is coming in already when the wall cuts in.
- **What was measured.** In a dungeon, looking ahead brought the snaps of
  more than a metre from 3 a minute to 0.7, and the hardest jolts down by
  three quarters. Carrying the camera's own turning on as well was wrong: two
  warnings in three never came true, since a turning camera stops or turns
  back before the wall it points at, and it brought the camera in too close
  (the player said it felt like being inside the character's head). Nor
  should it look ahead along a pivot that is itself heading into a wall: the
  player will turn. A "room" distance learned from how cramped a place is was
  tried and taken out: bouncy, never sure whether to be close or far.
- **With a shoulder,** the sweep goes out to the shoulder first and from
  there to the camera, so that a wall at the shoulder brings the camera in
  towards the player rather than through the wall.

## Order

Each step is its own commit, played between.

1. The settings system, with its own check.
2. The spring in `src/ease`, and the frame-rate check.
3. The world rig in place of the orbit camera, in play: the framings, the
   follow, the wheel, the limits, the cuts, the mouse, the stick and the
   reset. Flying keeps a plain camera; `--camera` still places it; the
   picture checks change, on purpose.
4. Settling in behind, with the left stick keeping its way.
5. Tilting with the slope.
6. Outdoors.
7. Then portal step 3.
