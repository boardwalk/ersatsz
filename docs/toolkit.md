# The interface toolkit

`assets/interface/ui.luau` draws windows and widgets: `local ui = require("@game/interface/ui")`. A script describes a window's contents as a tree of widgets, made by a function called the view. The toolkit lays the tree out and draws it every frame until the script asks for a new one.

```lua
local lit = false
local win = ui.window({
    title = "Lamp",
    view = function()
        return ui.column({
            gap = 8,
            ui.text({ "A lamp" }),
            ui.checkbox({ "Lit", checked = lit, on_change = function(on)
                lit = on
                win:refresh()
            end }),
        })
    end,
})
win:open()
```

The entry script calls `ui.draw(width, height)` once a frame, and `ui.handle_event(event)` for each event, returning what it returns.

## Refreshing

`win:refresh()` runs the view again. A node that kept its place in the tree, with the same kind and key, keeps its state: `ui.get_state(node)`. Children are matched by `key` if every child has one and no two are the same, and otherwise by position. Give a key to list rows and to anything that comes and goes.

A node's state also says how it stands: `hovered`, `pressed` and `focused`, and for a list `bar` while the mouse is on its scroll bar.

## Widgets

All sizes are in points. A colour is `{r, g, b, a}` from 0 to 1, as in [interface.md](interface.md). Children later in a tree are drawn over earlier ones.

Every widget takes these:

| Name | Meaning |
|---|---|
| `key` | Tells it apart from its siblings. |
| `width`, `height` | Its size. Without them, the size of its contents. |
| `fill` | Takes the room left along a row or down a column, shared evenly with others that fill. |
| `fill_across` | Takes a row's whole height. In a column every child takes the full width unless this is false. |
| `ground` | A colour behind it. |
| `on_click(node)` | Makes it clickable, and able to take the focus. |
| `disabled` | Takes no input. |

| Widget | Also takes | |
|---|---|---|
| `ui.row` | `gap = 4`, `pad = 0`, `enter_first`, children | Side by side, centred on the row's height. With `enter_first`, up and down go to its first widget, not to the nearest. |
| `ui.column` | `gap = 4`, `pad = 0`, children | One under another. |
| `ui.stack` | `pad = 0`, children | One over another, each at its own `left` and `top`. |
| `ui.list` | `gap = 0`, `max_height`, rows | Scrolls. `height` high, or as high as its rows up to `max_height`. |
| `ui.space` | | Empty room. |
| `ui.text` | words, `size = 14`, `color`, `align`, `outline`, `shadow`, `glow` | One line. `align` is `"left"`, `"center"` or `"right"`. The effects are those of `host.draw_text`. |
| `ui.button` | words, `lit` | `lit` draws it in the accent colour. |
| `ui.checkbox` | words, `checked`, `on_change(checked)` | |
| `ui.slider` | `value`, `min = 0`, `max = 1`, `step = 0`, `key_step = step`, `on_change(value)`, `on_release(value)` | `on_change` runs while it moves and `on_release` when it is released. Values are multiples of `step`, or of `key_step` with the arrow keys and the D-pad. A step of 0 moves freely. |
| `ui.menu` | `choices`, `selected`, `click_only`, `on_change(index, choice)` | One of several, stepped through with its arrows, or with left and right. With `click_only`, left and right go to the widgets beside it, and only a click or the action `select` steps. |
| `ui.picker` | `choices`, `selected`, `on_change(index, choice)`, `on_enter()`, `on_end(step)` | One of several, all shown under one another. Up and down choose, and `on_enter` runs for right and the button that selects. `on_end` runs for up on the first choice (-1) and down on the last (1). |
| `ui.field` | `text`, `secret`, `select_all`, `on_edit(text)`, `on_commit(text)`, `on_enter()` | A line to type in. Return, Tab or a click elsewhere commits it. Return then runs `on_enter`, or goes on to the next widget if there is none. Going back undoes it if it has an `on_commit` that has not heard it. `label` is the title of the keyboard on the screen. `secret` shows stars. With `select_all`, typing replaces the text that was there. |

`pad` is room inside the edges.

## Windows

`ui.window` takes:

| Name | Meaning |
|---|---|
| `view` | The function that makes its contents. |
| `x`, `y` | The position of its top left. |
| `anchor` | Used without `x` and `y`: `"top_left"`, `"top"`, `"top_right"`, `"left"`, `"center"` (the default), `"right"`, `"bottom_left"`, `"bottom"` or `"bottom_right"`. |
| `margin` | The distance an anchored window keeps from the picture's edges. |
| `width`, `height` | Its size. Without them, the size of its contents. |
| `ground`, `pad` | Its colour, and the room inside its edges. |
| `title` | Words for a title bar, which the window can be dragged by. |
| `on_close(window)` | Adds a close button to the title bar. |
| `level` | Higher windows are drawn over lower ones. At one level, the last one opened is on top. |
| `input` | If false, the mouse goes through it. |
| `modal` | Takes the keyboard and the gamepad while it is open. |
| `keep_typing` | Clicking in it does not take the focus from a text field. |
| `on_back(window)` | Runs when the player goes back (the action `back`, on Escape and the east button by default) while it is the modal window. |

Its functions:

| Function | |
|---|---|
| `open()`, `close()`, `is_open()` | |
| `refresh()` | Runs the view again. |
| `focus_first(key)` | Gives the focus to the widget with that key, or else to the first one. Call it after opening a window or changing its page, so that a gamepad can choose at once. |
| `move(x, y, width, height)` | A size that is nil stays the same. |
| `get_box()` | Returns x, y, width and height. |

## Input

`ui.handle_event` returns true if the interface took the event.

- **Mouse.** The top window under the mouse takes its buttons and wheel. A button pressed there keeps the mouse until it is released. The left button clicks widgets, moves sliders, drags windows by their titles and scrolls lists by their bars. Anything else goes to the game.
- **Typing.** A field with the focus takes the whole keyboard, but not the gamepad: the D-pad moves on from it, and `select` opens the keyboard on the screen (`keyboard.luau`). That types into whichever field has the focus.
- **Focus.** Otherwise the top modal window takes the keyboard and the gamepad. Tab and Shift+Tab go through its widgets in order. The arrow keys and the D-pad go to the nearest widget in that direction (left and right to one in the same row, if there is one), or change the slider or menu that has the focus. Holding the button that led to a slider or menu does not change it. The action `select` clicks. The left stick acts as the D-pad, and a held button repeats (`src/bindings/menu_pad.h`). The focus is only shown once a key or gamepad button has moved it.
- With no modal window open, keys go to the game.

When a window closes it releases the mouse and the focus, and a field in it commits its text.

## Other functions

| Function | |
|---|---|
| `ui.arrange(tree, x, y, width, height)` | Gives each node of a tree its box: `x`, `y`, `w` and `h`. |
| `ui.has_focus(node)` | Tells whether a node or one inside it has the focus. |
| `ui.get_typed()` | Returns the text field with the focus, or nil. |
| `ui.echo(field, width)` | A widget that shows what is typed in a field. |
| `ui.is_pointing()` | Tells whether the mouse was used last, and not a key or the gamepad. |
| `ui.is_equal(a, b)` | Compares two values, going into tables. |

`ui.theme` holds the colours and sizes used when a widget has none of its own. The types that scripts can name are `ui.Node`, `ui.Window`, `ui.WindowProps`, `ui.State`, `ui.Color`, and the props of each widget, such as `ui.ButtonProps`.

## Making a widget that takes input

Inside the toolkit a node can have more functions: `press(node, x, y)`, `drag(node, x, y)`, `release(node)`, `focus(node)`, `blur(node)`, and `handle_key(node, event)`, which returns true if it used the event. `focusable` lets it take the focus, and `typing` gives it the whole keyboard while it has it. `measurers` and `drawers` hold the function that sizes a kind of widget and the one that draws it.
