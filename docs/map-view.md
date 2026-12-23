# The map view

A view a player switches to for their bearings: a diorama, looked down on
from far off and high up. Agreed with the user on 2026-12-21.

## Why

Dungeons will grow larger and more tangled than the ones made now. The map
is there to give a player their bearings in one, not to solve it: it shows
where they have been, and a little way on.

## The user's steers

- A diorama, not a floor plan.
- Only the view for now: no map or compass to find, nothing marked on it
  (keys, doors, the way out). Maybe later.
- What is shown is the rooms the player has been in, and a little way
  ahead of them, as bzr's Guide shows a cell or two past what was walked:
  so that nobody has to look into every corner to fill the map in.
- Switching to it and back is quick and easy, and snaps, with no move
  between the two.
- On the land, later, the same mode looks down on the world from far off,
  as the game bzr enhanced did with its overhead camera, and with no
  special drawing. It should look like the dungeon's diorama when it
  comes. That is a feature of its own, but the mode is built so that it
  can take it.

## The design

**A mode of a seat's camera.** A key (M) or the gamepad's d-pad up snaps
the seat's camera to the map and back. In the map, the camera looks down
steeply from far off at the character, and the look controls turn it
round and zoom it. The world goes on, since it is shared: the character
stands still while its player looks at the map. Each seat of a split
screen has its own.

**What it shows.** Out on the land, the world as it is. In a dungeon, the
rock would hide everything, so the map draws the dungeon's hollows in its
place, built from its places (`world::Space`), which say exactly which
air is a room and which a passage. The rock is no help: it is the
dungeon's envelope with every hollow taken out, cut into boxes that run
across many rooms, so it cannot be shown or hidden room by room.

- Each place that is uncovered is drawn as its hollow: its floor and the
  inner faces of its walls, and no ceiling. A face is seen only from the
  room's side, so from above the near walls drop away and the far ones
  stand: the diorama's cutaway, from any angle, with nothing hidden
  frame by frame.
- Where a place opens onto another, its wall has a gap, whether or not
  the other is uncovered yet: a way on shows.
- What stands in a room, its pillars, ramps and platforms, is drawn as
  itself: those are the pieces in a place's air.
- The character is drawn where it is.
- Every floor that is uncovered is shown; the camera turns to see between
  them. Leaving out the floors above the character can come later if
  stacked dungeons need it.
- In the world's own colours and light, to begin with.

**How it is drawn.** The map's meshes are kept in the GPU scene like
anything else, in views of their own: a bit of its own for each seat.
While a seat is in the map, its pane's view draws that bit, from the map's
camera. The renderer needs nothing new.

**What is uncovered**, decided by the user: the place the character is
in, and the places that open onto it, each whole. (bzr's Guide went by
distance along the way, 30 m through openings, and a corridor a cell at a
time; the simpler rule was chosen here.)

**Kept** by the client, for as long as it runs, and nowhere else: the user
does not want it complicated this early, and it may change. (Kept on the
server with the character, so that it follows the character to another
machine, was the alternative.)

## Order

1. **The mode.** The key and the button, the snap there and back, the
   map's camera turning and zooming round the character, the character
   standing still. It draws the world as it is: out on the land it is the
   overhead view already, and in a dungeon it shows the rock. Done
   2026-12-21: `client::MapCamera` (what was the unused `OrbitCamera`),
   settings in the camera_map section (starts 55 degrees up and 40 m out,
   15 to 89 degrees, 10 to 400 m; how steep and how far are kept from one
   look to the next, and it opens facing the way the player looked); the
   look sent to the host is the map's while it is up, so a recording
   shows it.
2. **The dungeon's diorama.** The hollows' meshes, made from the places,
   with their openings, and what stands in them, in the map's views; the
   map in a roofed place draws them in place of the world. Everything is
   uncovered at this step, to see it whole. Done 2026-12-21:
   `view::make_place_meshes` (view/place_mesh.h), a mesh for each roofed place,
   made with a site's other meshes (aside) and kept beside its pieces'
   (`LevelMeshes::Placed::places`); a seat takes a third view bit for its
   map, which draws them and the character; the map is "in a roofed place"
   when the character's middle is. Where a place meets the open air or an
   open hollow, as the way in does the trench, it is open too. A look
   says whether the map was up, so a recording replays it; `--open-map`
   begins with it up, and the check picture `map` is the dungeon's from
   its first room.
3. **Uncovering.** By the rule above, held by the client while it runs.
   Put off by the user on 2026-12-21, with the map left as step 2 made
   it for now: every place shown. Portals are not on the map, as nothing
   is marked on it; were they to be, a doorway there would need a look of
   its own, since the map draws nothing seen through one.
