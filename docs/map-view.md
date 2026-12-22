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

**What is uncovered.** As bzr's Guide (`data/scripts/guide.lua`, `see`):
the place the character is in, and whatever can be reached from where it
stands through openings within 30 m along the way. A room is uncovered
whole; a passage, which is one place however long, box by box, as the
Guide uncovers a corridor a cell at a time, so that the mouth of a passage
does not give away where it ends.

## Open

- Where what a character has uncovered is kept: on the server with the
  character, worked out there from where the character goes and sent to
  its client, so that it follows the character to another machine (my
  recommendation); or in a file on the client; or for the session only.
- Uncovering by distance along the way, as above, or simply the place the
  character is in and the places that open onto it.

## Order

1. **The mode.** The key and the button, the snap there and back, the
   map's camera turning and zooming round the character, the character
   standing still. It draws the world as it is: out on the land it is the
   overhead view already, and in a dungeon it shows the rock.
2. **The dungeon's diorama.** The hollows' meshes, made from the places,
   with their openings, and what stands in them, in the map's views; the
   map in a roofed place draws them in place of the world. Everything is
   uncovered at this step, to see it whole.
3. **Uncovering.** By the rule above, held by the client for the session.
4. **Keeping it**, as the open question above settles.
