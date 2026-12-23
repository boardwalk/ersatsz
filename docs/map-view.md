# The map view

A view that shows players where they are: a diorama, seen from far away and high up. Agreed with the user on 2026-12-21.

## Purpose

Dungeons will become larger and more complicated than they are now. The map helps players to find their way in one, without solving it for them. It shows where they have been, and a little more.

## What the user asked for

- A diorama, not a floor plan.
- Only the view for now. There is no map or compass to find, and nothing is marked on it, such as keys, doors or the exit. That may come later.
- It shows the rooms that the player has been in and a little further, as bzr's Guide shows a cell or two past the explored part. Nobody should have to look into every corner to complete the map.
- Switching to it and back is quick and easy, without a camera movement.
- Later, the same mode will show the landscape from far above, as the overhead camera did in the game that bzr improved, without special drawing. It should look like the dungeon's diorama. That is a separate feature, but the mode must allow for it.

## The design

**A camera mode for each player.** M, or up on the D-pad, switches the player's camera to the map and back. The map camera looks steeply down at the character from far away, and the look controls turn and zoom it. The world is shared, so it keeps running, and the character stands still while its player looks at the map. In split screen each player has their own map.

**What it shows.** Outdoors it shows the world as it is. In a dungeon, the rock would hide everything. The rock cannot be shown or hidden by room, because it is made of boxes that each cover many rooms. So the map draws the dungeon's spaces instead (`world::Space`), which say exactly which air is a room or a passage.

- Each uncovered space is drawn as its floor and the inner sides of its walls, without a ceiling. Walls are only visible from the inside, so from above, the near walls disappear and the far walls stay. This cutaway works from every angle, without hiding anything in particular frames.
- A wall has a gap where the space opens into another one, even if that one is not uncovered yet. So the ways to continue are visible.
- Pillars, ramps and platforms in a room are drawn as they are. They are the pieces in the air of a space.
- The character is drawn where it is.
- Every uncovered floor is visible, and the player turns the camera to see between them. Hiding the floors above the character can come later, if stacked dungeons need it.
- It uses the colours and light of the world for now.

**How it is drawn.** The map's meshes are in the GPU scene, in a view of its own for each player. While a player looks at the map, their pane draws that view with the map camera. The renderer needed nothing new.

**What is uncovered.** The user chose this rule: the space that the character is in, and the spaces that open into it, each as a whole. bzr's Guide used a distance of 30 m through openings, and showed corridors cell by cell.

**What is saved.** Only the client remembers what is uncovered, and only while it runs. The user wants to keep this simple for now, and it may change. The alternative was to save it on the server with the character, so that it is the same on every machine.

## Steps

1. **The mode.** Done on 2026-12-21: `client::MapCamera`, with settings in the section `camera_map`. It starts 55 degrees above the character and 40 m away, with limits of 15 to 89 degrees and 10 to 400 m. It keeps its angle and distance until the next time, and always opens in the direction that the player was looking. The host is sent the map camera while the map is open, so recordings show it.
2. **The dungeon's diorama.** Done on 2026-12-21: `view::make_place_meshes` makes a mesh for each roofed space, in the background together with the other meshes of a site. The map uses them when the middle of the character is in a roofed space. A space that opens into the open air also has a gap there, such as the entrance into the trench. Recordings store whether the map was open, `--open-map` starts with it open, and the check picture `map` shows the dungeon from its first room.
3. **Uncovering.** The user postponed this on 2026-12-21, so the map shows every space for now. Portals are not on the map, because nothing is marked on it. If they are added, a doorway needs a special appearance there, because the map does not draw views through doorways.
