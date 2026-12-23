# The saved world

A host saves its world in the folder `world`, inside the folder given with `--keep` or the user's folder. It is an LMDB store that only one process can have open at a time. `src/game/host.cpp` reads and writes it, and `ersatsz-store dump FOLDER` prints what is in it.

Numbers in keys have ten digits, so that keys sort by number. Values are encoded as described in `src/record/fields.h`.

| Key | Value |
|---|---|
| `world/format` | The version of this format, `kFormat` in `host.cpp`. |
| `world/realm` | The world's own random number, which is mixed into the passwords of its accounts. |
| `world/next_site` | The number of the next site. Numbers are never reused. |
| `world/objects` | What the simulation keeps besides the objects themselves: unused ids, and messages not handled yet (`sim::ObjectsKept`). |
| `account/NAME` | An account (`account::Account`). |
| `column/EAST/SOUTH` | The contents of a column of sectors, if it has any (`sim::Rested`). Read when the column wakes. |
| `site/N` | The placement of site N (`places::Placement`). Read when the site is first needed. |
| `site_over/EAST/SOUTH/N` | Empty. Says that site N is over that column, which is how sites are found. |
| `player/N` | Player N (`places::Player`). |
| `holding/N` | The objects that player N's character holds, including objects inside objects. Read when the player joins. |

If the format of a saved world is not the current one, its folder is renamed to `world-format-N` and a new world is made. Adding a field to something that is saved does not need a new format.
