# Ideas

Things that might be worth building. Known problems are in `issues.md`. Add ideas here as they come up, and remove them when they are built or given up.

- **A tool for looking through a recording** (the user, 2026-12-19): follow any player in range, pause, play faster, and move the camera by hand. Recordings already have all the data for this, but nothing is built yet.
- **An effect on portals that show another place** (planned on 2026-12-16), such as warping, a glow or particles, so that they look special. There is none for now.
- **More that a kind can say about its objects** (the user, 2026-12-24): what a tooltip needs, or the category to list it under in an inventory panel. `get_look` and `get_use_reach` are the first such functions. Wait for real cases before making it general.
- **More for developers to see while playing** (the user, 2026-12-24): the markers (`screen.markers`) are the first of it. Whole interfaces could show more when it is on, as the inventory does now for everybody.
- **Messages on the screen for debugging** (the user, 2026-12-24), like the "spew box" in bzr: lines of text that stack up over the world and disappear after a few seconds.
- **Prototypes for items** (the user, 2026-12-24): describe an item once, so that items are not made from scratch each time, and a change to the description changes every one that exists. For now, kinds and values are enough.
- **Standing still to attack** (the user, 2026-12-26): an attack could hold the character in place while its animation plays, so that nobody can run and swing at once. For now, attacks work at any speed, also in a sprint. Later, if at all.
- **Half the ticks in an emergency** (the user, 2026-12-26): when a server cannot keep up, the whole simulation goes from 60 to 30 ticks a second, on every machine at the same tick. Scripts are ready for it, because they do not count ticks. Tried on 2026-12-26 with a build for 30: attacks, healing and running take as long as before, and a jump is 10 cm lower. To do it while the game runs:
  - The host sends the change of rate like the other changes between ticks, and the rate becomes part of the simulation's state.
  - World time is the tick divided by 60 now. It has to be counted by itself, since ticks would no longer be equally long.
  - The physics step, the pace of the host and the clients, and the drawing between ticks use the current rate instead of a constant. Waits in the host and the network that are a number of ticks need a look, such as the two seconds in `src/session/predictor.cpp`.
- **Fewer turns for some scripts** (the user, 2026-12-26): an object far away could get a turn every second or fourth tick. `sim.turn_seconds` is then longer for it. Players' characters should keep every turn, because a press of a button and the sweep of an attack need them. A body has to move on between its turns.
