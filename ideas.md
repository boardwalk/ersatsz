# Ideas

Things that might be worth building. Known problems are in `issues.md`. Add ideas here as they come up, and remove them when they are built or given up.

- **A tool for looking through a recording** (the user, 2026-12-19): follow any player in range, pause, play faster, and move the camera by hand. Recordings already have all the data for this, but nothing is built yet.
- **An effect on portals that show another place** (planned on 2026-12-16), such as warping, a glow or particles, so that they look special. There is none for now.
- **More that a kind can say about its objects** (the user, 2026-12-24): what a tooltip needs, or the category to list it under in an inventory panel. `get_look` and `get_use_reach` are the first such functions. Wait for real cases before making it general.
- **Models and animation in looks** (agreed with the user, 2026-12-24): a part of a look could name a model, an animation and the tick when it started, with sizes, colours and speeds as parameters. The client would play it, and the simulation would know nothing about it (docs/simulation.md, Looks).
- **More for developers to see while playing** (the user, 2026-12-24): the markers (`screen.markers`) are the first of it. Whole interfaces could show more when it is on, as the inventory does now for everybody.
- **Messages on the screen for debugging** (the user, 2026-12-24), like the "spew box" in bzr: lines of text that stack up over the world and disappear after a few seconds.
- **Prototypes for items** (the user, 2026-12-24): describe an item once, so that items are not made from scratch each time, and a change to the description changes every one that exists. For now, kinds and values are enough.
