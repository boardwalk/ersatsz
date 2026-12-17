# Issues

A running list of what is known to be wrong, slow or unfinished. Add to it
as things are found; take an entry out when it is fixed, saying so in the
commit.

## The world as players come to it

- **Placing a site gets slower as the world fills.** Every search checks
  the new site against every site in the world, not only those near it, and
  what the simulation is given near the character (`Places::near`) goes
  through every site too. Measured 2026-12-16, one player on level land:
  16 ms a site with 200 sites in the world, 33 ms with 400. That would be
  about 0.8 s a site at 10,000 sites and 8 s at 100,000, counting every
  player's. Fix: index sites by area.
- **A journey that finds nothing stays stuck.** If no site can be found,
  that player gets no more for the rest of the session, and nothing tells
  them. Not seen on level land.
- **More than one player works only by sharing a folder.** Other players'
  trails are read once, when the game starts; the file of places is
  written whole each time; two games at once would overwrite each other's
  sites. The server is meant to replace this.
- **On level land, sites get more and more noticed.** With nothing to hide
  behind, a tower is in sight from everywhere near. In a ten-minute bot run
  sites 3 to 5 were placed where they would be noticed for 79, 156 and
  265 s. The ranking falls back to the least noticed, as meant, but on
  level land it is hardly choosing. Accepted for now (2026-12-16): where a
  tower cannot go unnoticed it fades in, and changes to the land's shape
  over time are expected to give more places out of sight.
- **Only the next site counts, and nothing shows which one that is.** Two
  sites ahead are placed and both towers can be in sight, but only the
  one the player is going to counts as done, and only by coming out of
  its portal. Doing the other first counts for nothing and is not
  remembered. Found 2026-12-16 when the count would not go up in play.
  The direction (2026-12-16): placed content offers things to do rather
  than an order to do them in, so the journey should count whichever site
  is finished; strict order is only for quests that need it. Later.

## Portals

- **The camera jumps through a portal when it loses sight of the
  character** through the doorway before its own eye gets there: the
  character turning off along the far side straight after going through,
  as the bot does. It is carried over where it is, which can be inside the
  ground on the far side.
- **A faint seam shows where the two halves of a character in a doorway
  meet,** from the shading either side.
- **Only one doorway at a time is seen through:** the nearest in sight,
  within 100 m. Any other doorway in sight is drawn as a flat panel of the
  sky's colour, and so is a doorway seen through a doorway.
- **What is seen through a doorway is only what is already loaded.** Every
  way out leads to the stone beside its own dungeon, close by, so this does
  not show yet; a portal that leads far would show the land round the
  camera, not round where it leads.
- **The doorway is cut by the middle of each pixel** where a view is cut
  into, so its edge against the cut is not smoothed as the world's is.
- **Haze through a doorway is measured from the camera carried through,**
  not from the doorway. It makes no difference at the haze's distance.

## Frame rate

- **The world scene keeps the graphics card busy about 11 ms a frame** in
  a 1280x720 window at twice the pixels (2560x1440): about 90 fps, short
  of the 120 Hz screen. The game's own work is about 1 ms of that, and
  presenting frames differently changes nothing. Measured 2026-12-16 on
  the Radeon 8060S, with a Sunshine stream running.
- **Some sessions run at a flat 20 fps for no known reason.** On
  2026-12-16 every session from 21:03 on held exactly 3 ticks a frame,
  inside a dungeon and out; the ones before held a flat 60. Those
  recordings replay at about 90 fps here, over the same stream. Seen in
  bzr too, possibly to do with focus. The window's title now says whether
  a frame waits on the graphics card or on the screen: look there the
  next time.

- **Above 60 fps nothing new is shown every other frame.** The world and
  the camera move only on ticks, 60 a second, and nothing is drawn between
  them; at 120 Hz frames go 1, 0, 1, 0 ticks, and unevenly when the rate
  wanders. Showing more than 60 a second would take drawing between ticks.

## Simulation

- **When a site is placed depends on the clock.** The search for the next
  site runs on another thread and is taken up at the first tick after it
  finishes, so the tick a new site appears on, and becomes solid, varies
  from run to run. A recording in which a site was placed may play again
  differently, and two machines would disagree. It belongs with the
  server: a placement arriving as a message for a stated tick, recorded as
  input is.
- **Falling more than 0.25 s behind drops the rest.** A frame runs at most
  15 ticks, and time past that is not made up: the world runs slower than
  the clock. Alone that is harmless; shared, a machine behind the others'
  ticks would have to catch up or be put right, and nothing does that yet.

## Checks

- **`--viewcheck 40` takes 18 s** at `--size 480x270`, and over a minute at
  the default size: over the 10 s limit. It is run by hand, not by
  `build.py check`.
- **`--landcheck` takes 6.8 s** of wall time and 15.8 s of processor time.
- **About 1.6 s of the world check is the map checks** (valleys, ground,
  beds, what is stood on), which test terrain code that is parked while
  the land is level.
- **`CHECK_CHECKSUM` (`ed311261c726b2e0`) has only been checked on x86-64
  Linux.**

## Not checked since the land was made level

- The buried part of a placed piece showing from under the ground.
- The ground beside a cutting hiding the character on its ramp, with the
  camera off to one side.

## Noted for later

- Portals you can see through (planned 2026-12-16) will want some effect
  eventually, such as warping, a glow or particles, so that they read as
  something special. None to begin with.
