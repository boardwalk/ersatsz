# The interface's scripts

The menus and everything else that is drawn flat over the world come from Luau scripts in `assets/interface`. `src/interface` runs them. They are type-checked by `build.py lint`, with types in `assets/interface/types` that are generated from the C++ code by `ersatsz-luaucheck --write`. The windows and widgets are described in [toolkit.md](toolkit.md).

`ersatsz-luaucheck`, run from the root of the repository, checks these scripts, the kinds, the planner and the checks of the game ([checks.md](checks.md)). Besides Luau's own rules, a table may not have fields that its type does not name, so that a misspelt property is an error. The kinds may not use numbers that differ between machines ([simulation.md](simulation.md)). `tools/luaucheck/checks` has tests for these rules. Each line with a mistake ends in `-- wrong: NAME`.

## The entry script

The game starts one script, normally `main.luau`. It returns a table:

```lua
return {
    frame = function(facts, width, height) ... end,
    event = function(event) ... end, -- optional
}
```

- `frame` is called for every frame and draws the interface. `facts` has the information from the game (`src/interface/facts.h`).
- `event` is called with each event before the game sees it. It returns true to keep the event from the game.

Every client reads the scripts from its own files, and never gets them from a server, because they see what is typed, such as passwords. They are read when a session or the main menu starts, and again when the world changes to new scripts ([running.md](running.md)). All of them then start again and nothing is kept. If a script fails or takes too long, the error is logged and shown in place of the interface.

## Functions

`local host = require("@host")` has these functions:

| Function | What it does |
|---|---|
| `fill(left, top, right, bottom, color)` | Draws a rectangle, with its edges on whole pixels. |
| `draw_text(x, baseline, words, size, color, effects)` | Draws a line of text and returns its width. |
| `measure(words, size)` | Returns the width of a line of text. |
| `get_metrics(size)` | Returns the height above the baseline and the depth below it. |
| `clip(left, top, right, bottom)` | Limits drawing to a box, inside the current one. |
| `unclip()` | Goes back to the box before. |
| `set_text_input(wanted)` | Turns typing on or off. |
| `get_object(id)` | Returns the object with an id, such as a player's character (`facts.players`). |
| `get_held(object)` | Returns what an object holds. |
| `get_values(object)` | Returns the values of an object by name, without positions. |
| `get_objects_in_view(character, reach)` | Returns the objects that the player of a character has on the screen within `reach` metres of it. What is furthest from the camera comes first. Each has `object`, `x` and `y` (the top of the object, which can be just outside the player's part of the window), `distance` from the character in metres, and `hidden`, which is true behind a wall or another solid thing. Objects without a look are left out, and so is what is only seen through a portal. It is empty while the player looks at the map. |
| `add_style(character, object, style)` | Changes how an object is drawn for this frame, on the screen of the character's player. A style can have a `tint`, a colour that is mixed in, with `a` as how much. An object can get several styles, which are applied in order. It does nothing on the map. |
| `send_request(character, name, values)` | Asks a character of a player here for something. Its script gets it with `sim:get_requests`, if its kind declares it (`requests`). |
| `limit_input(character)` | From now on only the player of this character can use the interface, and the others play on. Without a character, everyone can again. |
| `request({ what = NAME, ... })` | Asks the game to do something (`src/interface/requests.h`). |

Objects read as they do in the scripts of kinds: `object.kind`, `object.owner`, `object.velocity` and the values that their kind gives them, such as `object.health`. A value is nil if there is no such object or value, or if it is a position. Scripts can only read them in `frame`, and cannot change them. The same object is equal each time, so it can be a key of a table.

Positions and sizes are in points from the top left. The game chooses how many pixels a point has. A colour is `{r, g, b, a}` with values from 0 to 1, in sRGB. `a` is 1 if it is left out. Later drawing covers earlier drawing.

Text can have effects under it. Each is optional, and the sizes shown are the defaults:

```lua
{
    outline = { color = { 0, 0, 0 }, width = 1 },
    shadow = { color = { 0, 0, 0, 0.6 }, x = 1, y = 1, softness = 0 },
    glow = { color = { 1, 0.8, 0.3 }, width = 4 },
}
```

They can reach a quarter of the text size, or an eighth for text of 40 pixels and more.

## Labels

`labels.luau` draws a label over characters and baddies: a name, a stripe whose colour says what the object is to the player, and its health. `make_label` decides which objects have one and what it says. A player's own label only shows with less than 90% of their health. Labels fade when something is in the way, and from 25 to 30 m.

## Inventory

`inventory_panel.luau` lists what a character holds, with buttons that send it the requests `use` and `drop`. The engine knows nothing about it. It is limited to the player who opened it, and closes when they open the map or someone joins.

## Highlights

`highlights.luau` brightens the object that each player's character would use, which the script of the character keeps in `usable`.

## Settings

`local settings = require("@settings")` has these functions:

| Function | What it does |
|---|---|
| `list()` | Returns the sections: `{name, help, settings}`. Each setting has `key`, `help`, `kind`, `value`, `default` and `at_start`. The kind is `"number"` (with `min`, `max` and `whole`), `"boolean"`, or `"choice"` (with `names`). |
| `set(section, key, value, keep)` | Changes a setting, and saves it if `keep` is true. Returns true, or false and a message. |
| `count_changes()` | Returns a number that goes up when a setting changes. |

## Events

`event.kind` is one of these:

| Kind | Fields |
|---|---|
| `mouse_move` | `x`, `y` |
| `mouse_down`, `mouse_up` | `name` (`left`, `middle`, `right`, `x1`, `x2`), `x`, `y` |
| `wheel` | `x`, `y`: steps to the side and away from the player |
| `key_down`, `key_up` | `name` (SDL's name in lower case, such as `left_shift`), `repeated`, `shift`, `ctrl`, `alt` |
| `pad_down`, `pad_up` | `name` (`south`, `east`, `west`, `north`, `dpad_up`, `start`, `left_shoulder` and so on) |
| `pad_axis` | `name` (`left_x`, `left_y`, `right_x`, `right_y`, `left_trigger`, `right_trigger`), `value` from -1 to 1, with down and right positive |
| `action` | `name`: something the player has bound to a button: `select`, `go_back`, `toggle_menu` or `toggle_inventory`; and `character`, the id of the character whose player did it, if there is one. `select` and `go_back` come first, and if the script returns false, the button does whatever else it is bound to |
| `text` | `text`: what was typed, only while typing is on |

## Modules

`require("@game/interface/name")` runs `assets/interface/name.luau` once and returns its result. `@game` stands for `assets`, or for the folder of another game. The interface can use the scripts that kinds share too, such as `@game/kinds/shared/health`, so that a rule is only written once. It runs its own copy of them. `@sim` only has types. The scripts run in a sandbox: they cannot change the libraries or use files, and each has its own globals.
