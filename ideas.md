# Ideas

Things that might be worth building. Known problems are in `issues.md`. Add ideas here as they come up, and remove them when they are built or given up.

- **A tool for looking through a recording** (the user, 2026-12-19): follow any player in range, pause, play faster, and move the camera by hand. Recordings already have all the data for this, but nothing is built yet.
- **An effect on portals that show another place** (planned on 2026-12-16), such as warping, a glow or particles, so that they look special. There is none for now.
- **More that a kind can say about its objects** (the user, 2026-12-24): what a tooltip needs, or the category to list it under in an inventory panel. `get_look` and `get_use_reach` are the first such functions. Wait for real cases before making it general.
- **More for developers to see while playing** (the user, 2026-12-24): the markers (`debug.markers`) are the first of it. Whole interfaces could show more when it is on, as the inventory does now for everybody.
- **Messages on the screen for debugging** (the user, 2026-12-24), like the "spew box" in bzr: lines of text that stack up over the world and disappear after a few seconds.
- **Prototypes for items** (the user, 2026-12-24): describe an item once, so that items are not made from scratch each time, and a change to the description changes every one that exists. For now, kinds and values are enough.
- **Standing still to attack** (the user, 2026-12-26): an attack could hold the character in place while its animation plays, so that nobody can run and swing at once. For now, attacks work at any speed, also in a sprint. Later, if at all.
- **Half the ticks in an emergency** (the user, 2026-12-26): when a server cannot keep up, it goes from 60 to 30 ticks a second by itself, and back later. The rate can change while the world runs (docs/simulation.md, Tick rate), but nothing decides when.
- **Fewer turns for some scripts** (the user, 2026-12-26): an object far away could get a turn every second or fourth tick. `sim.turn_seconds` is then longer for it. Players' characters should keep every turn, because a press of a button and the sweep of an attack need them. A body has to move on between its turns.
