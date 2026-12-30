# The saved world

A host saves its world in the folder `world`, inside the folder given with `--keep` or the user's folder. It is an LMDB store that only one program at a time can have open to change it. `store::Store::open_to_write` takes a lock (`open.lock` in the folder) and holds it until the store is closed. `open` needs no lock, and its store cannot be written to. `src/game/host.cpp` reads and writes it, and `ersatsz-store dump FOLDER` prints what is in it.

Numbers in keys have at least ten digits. Values are encoded as described below.

| Key | Value |
|---|---|
| `world/format` | The version of this format, `kFormat` in `host.cpp`. |
| `world/realm` | The world's own random number, which is mixed into the passwords of its accounts. |
| `world/host_key` | The secret key of the server that runs this world. Clients recognize the server by the public one, and passwords depend on it. |
| `world/objects` | What the simulation keeps besides the objects themselves: unused ids, and messages not handled yet (`sim::ObjectsState`). |
| `world/time` | The world time in seconds, and the date when it was saved (`game::SavedTime`). |
| `world/tick_rate` | The ticks a second. 60 if it is missing. |
| `world/send_rate` | How often the host sends packets to each client in a second. 20 if it is missing. |
| `account/NAME` | An account (`account::Account`). |
| `world/forget_times` | The sleeping columns that are to be forgotten, each with the world time when. See Forgetting. |
| `column/EAST/SOUTH` | The contents of a column of sectors, if it has any (`sim::ColumnContents`), and whether it was forgotten. Read when the column wakes. |
| `place/ID` | What the ground of the dungeon with this id depends on (`places::Placement`): a copy of the values of its object, written together with it. Read when the place is first needed. |
| `place_made/ID` | The hash of the place when the host last made its ground (`game::make_place_hash`). |
| `column_place/EAST/SOUTH/ID` | Empty. Says that this place claims ground in that column, which is how places are found. |
| `player/N` | Player N: what the host knows of them (`places::Player`), their `character` as an object, and the `held_objects` that it holds, including objects inside objects. |
| `trail/N` | Where player N has been (`places::Trail`): a list with five numbers for each stay, which are the cell, the second of play when they came and how long they stayed. It is long, so it is only written once a minute and when they leave. |

Old worlds are not converted. Any change to what is saved raises `kFormat`, and then a world with another format is renamed to `world-format-N` and a new one is made. If there is one with that name already, a number is added. None is ever deleted.

## Writing

The host works in memory, and a thread of the store writes to the disk, so ticks never wait for it. Changes are given in batches. A read finds what waits to be written in memory, so it does not wait either. A batch is written completely or not at all, and batches are written in order. If the program or the machine stops, the newest batches may be lost, but nothing is left half written.

If the store cannot be written to or read, for example because the disk is full, the program logs the reason and ends at once, as it does when a script fails. So nothing is saved on top of a gap, and nobody plays on in a world that is no longer saved. The world is then as it was at the last save.

While there are players, the host saves once a minute (`kSaveSeconds`), so a crash loses at most about a minute. It also saves for a new character, when a player leaves, before it reads new scripts, and when it closes. Columns that have not changed since they were last written are skipped. A saved column that cannot be read stops the program, because going on would save an empty one over it.

## Forgetting

What the world places can be made again from the seed of its dungeon, so it is not kept for good. Once a column has been asleep for 10 minutes of world time (`kForgetTicks`), the host forgets it (`game::ColumnStore`). Time counts while the world is closed too. A player in or next to the column keeps it awake, and starts the time over.

An object says with its value `decays_at` if it should stay ([simulation.md](simulation.md), Objects):

| `decays_at` | While someone is near | Once the column is forgotten |
|---|---|---|
| not set, as for anything the world places | stays | gone, and made again when someone comes |
| a time, as for anything a player puts down | goes at that time | goes at that time |
| `math.huge` | stays | stays |

- An object that holds another stays as long as that does, and the other way round. The values of the partition itself always stay.
- When a player comes to a column that is new or was forgotten, the host sends the objects of its places again (`Host::fill_bare_columns`). The partition ignores those that are still there, by dungeon and index. So a placed object that is to be gone for good must leave something behind that stays, with its dungeon and index, such as an empty chest.
- Places, players and accounts are not in columns, and are never forgotten.
- At most one column is forgotten in a tick, because it may have to be read from the disk first.
- Columns are forgotten one by one, so a lock may be made again while its old key still lies in the next column. The objects that others make know their maker, and go when it is gone (`assets/kinds/shared/made.luau`).

## How values are encoded

A value (`record::Value`) is null, a boolean, an integer, a float, text, bytes, a list, or a map with text as names. Since each value has its type with it, tools can show and change any of them without knowing what they are for.

Values are stored and sent as CBOR (RFC 8949), always in its deterministic form: integers and lengths take as few bytes as possible, and map names are sorted by length and then by bytes. Floats keep the width that they have in the code. The reader accepts other valid CBOR too, except tags, `undefined`, items without a length, map names that are not text, out of order or there twice, and negative integers that do not fit in 64 bits.

A struct is saved as a map of its fields. A `describe` function beside the struct lists them:

```cpp
template <typename Fields> void describe(Fields& fields, Player& player) {
    fields("number", player.number);
    fields("start", player.start);
}
```

When reading, missing fields keep their defaults, and unknown names are ignored. That lets scripts leave fields out. It is not for reading old saves.

A type that needs another form has its own functions instead:

```cpp
record::Value encode(const Cell& cell);
bool decode(const record::Value& value, Cell& cell);
```

A `std::variant` is saved as a list of two: the `kName` of the type that it holds, and the value (`src/record/variant.h`).

## Looking into it

`ersatsz-store` shows and changes a store as text. `FOLDER` is the folder `world`. It can read a store that a game or a server has open, but not change it, because the host works in memory and would overwrite the changes.

| Command | |
|---|---|
| `dump FOLDER [PREFIX]` | Prints every key and value, or those with a prefix. |
| `load FOLDER [FILE]` | Adds the keys and values of a dump, from a file or standard input. Creates the store if there is none. |
| `get FOLDER KEY` | Prints a value. |
| `put FOLDER KEY VALUE` | Sets a value. |
| `erase FOLDER KEY` | Removes a key. |
| `account FOLDER ...` | See [accounts.md](accounts.md). |

## Dumps

`ersatsz-store dump` prints each key with its value, and `ersatsz-store load` reads the same format:

```
"player/0000000001": {"name": "ann", "number": 1}
"world/format": 16
"odd": raw h'00ff'
```

`raw` marks a value that is not CBOR. Values are written in the notation of RFC 8949:

| Text | Value |
|---|---|
| `null`, `true`, `false` | Null and booleans. |
| `42`, `-7` | Integers. |
| `1.5`, `-0.0`, `1e+20`, `NaN`, `Infinity`, `-Infinity` | Floats of four bytes. They always have a point or an exponent, or are named. |
| `1.5_3` | A float of eight bytes. |
| `"text \" \\ \n \t \u0007"` | Text. |
| `h'00ff'` | Bytes. |
| `[1, "two", [3]]` | A list. |
| `{"name": 1, "other": [2]}` | A map. |

Reading a dump gives back exactly the same values, except that every NaN becomes the usual one.
