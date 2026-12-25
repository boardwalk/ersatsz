# The saved world

A host saves its world in the folder `world`, inside the folder given with `--keep` or the user's folder. It is an LMDB store that only one process can have open at a time. `src/game/host.cpp` reads and writes it, and `ersatsz-store dump FOLDER` prints what is in it.

Numbers in keys have ten digits, so that keys sort by number. Values are encoded as described below.

| Key | Value |
|---|---|
| `world/format` | The version of this format, `kFormat` in `host.cpp`. |
| `world/realm` | The world's own random number, which is mixed into the passwords of its accounts. |
| `world/next_site` | The number of the next site. Numbers are never reused. |
| `world/objects` | What the simulation keeps besides the objects themselves: unused ids, and messages not handled yet (`sim::ObjectsState`). |
| `world/time` | The world's tick, and the date when it was saved (`game::SavedTime`). |
| `account/NAME` | An account (`account::Account`). |
| `column/EAST/SOUTH` | The contents of a column of sectors, if it has any (`sim::ColumnContents`). Read when the column wakes. |
| `site/N` | The placement of site N (`places::Placement`). Read when the site is first needed. |
| `column_site/EAST/SOUTH/N` | Empty. Says that site N is over that column, which is how sites are found. |
| `player/N` | Player N: what the host knows of them (`places::Player`), their `character` as an object, and the `held_objects` that it holds, including objects inside objects. |

Old worlds are not converted. Any change to what is saved raises `kFormat`, and then a world with another format is renamed to `world-format-N` and a new one is made.

## Writing

The host works in memory, and a thread of the store writes to the disk, so ticks never wait for it. Changes are given in batches. A batch is written completely or not at all, and batches are written in order. If the program or the machine stops, the newest batches may be lost, but nothing is left half written.

The host saves when a player joins or leaves, when sites change, and when it closes. While there are players it also saves at least once a minute (`kSaveTicks`), so a crash loses at most about a minute.

## How values are encoded

A value (`record::Value`) is null, a boolean, an integer, a float, text, bytes, a list, or a map with text as names. Since each value has its type with it, tools can show and change any of them without knowing what they are for.

Values are stored and sent as CBOR (RFC 8949), always in its deterministic form: integers and lengths take as few bytes as possible, and map names are sorted by length and then by bytes. Floats keep the width that they have in the code. The reader accepts other valid CBOR too, except tags, `undefined`, items without a length, map names that are not text or appear twice, and negative integers that do not fit in 64 bits.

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

`ersatsz-store` shows and changes a store as text. `FOLDER` is the folder `world`. It can read a store that a game has open, but the game does not see changes and may overwrite them.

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
