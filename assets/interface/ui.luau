-- The interface's toolkit: `local ui = require("./ui")`.
--
-- A script describes what a window shows as a tree of widgets, from a function
-- of its own state (the view). The toolkit lays the tree out, keeps it, and
-- draws it every frame until the script asks for it again:
--
--   local lit = false
--   local win = ui.window{ title = "Lamp", view = function()
--       return ui.column{ gap = 8,
--           ui.text{ "A lamp" },
--           ui.checkbox{ text = "Lit", checked = lit, on_change = function(on)
--               lit = on
--               win:refresh()
--           end },
--       }
--   end }
--   win:open()
--
-- and from the entry's frame function, once a frame, ui.frame(width, height)
-- draws every window open.
--
-- After a change, win:refresh() runs the view again and lays the tree out
-- again. A node that kept its place in the tree (the same kind, at the same
-- key) keeps its `state`, a table the toolkit gives each node for what it
-- remembers between refreshes: ui.state(node). The children of a row, a
-- column, a stack or a list that all have a `key`, no two the same, are
-- matched by key and not by place: give list rows and anything that comes and
-- goes a key.
--
-- Widgets (all take `key`, `width`, `height`; `fill`, to take the room left
-- over along a row or down a column, shared evenly with the others that ask
-- for it; `fill_across`, to take a row's whole height (down a column every
-- child takes the column's width unless this is false); and `ground`, a colour
-- laid over its whole box, under what is in it):
--
--   ui.row{ gap = 4, pad = 0, ...children }     side by side, each centred on
--                                               the row's height
--   ui.column{ gap = 4, pad = 0, ...children }  one under another
--   ui.stack{ pad = 0, ...children }            one over another, each at its
--                                               `left` and `top` in the stack
--                                               (0 without) and its own size,
--                                               or with `fill` all the stack's
--   ui.text{ "words", size = 14, color = {r, g, b, a}, align = "left" }
--                                               a line of text, in its box at
--                                               its `align`: "left", "center"
--                                               or "right"; with `outline`,
--                                               `shadow` or `glow`, drawn
--                                               with those under it (see
--                                               host.draw_text)
--   ui.space{ width = 0, height = 0 }           room, or with `fill`, all that
--                                               is left
--   ui.button{ "words", on_click = function(node) end, disabled = false }
--   ui.checkbox{ "words", checked = false, on_change = function(checked) end }
--   ui.slider{ value = 0, min = 0, max = 1, step = 0,
--              on_change = function(value) end, on_release = function(value) end }
--                                               on_change while it is moved,
--                                               on_release once it rests; a
--                                               step of 0 moves it freely
--   ui.menu{ choices = {"a", "b"}, selected = 1,
--            on_change = function(index, choice) end }
--                                               one of several, stepped
--                                               through by its arrows
--   ui.field{ text = "", on_commit = function(text) end,
--             on_edit = function(text) end }   a line of text to type in:
--                                               on_edit at every change,
--                                               on_commit when it is done
--                                               with by Return, Tab or a click
--                                               away; Escape puts it back
--   ui.list{ gap = 0, ...rows }                 rows one under another that
--                                               scroll, in a box `height` high,
--                                               or with `max_height`, as high
--                                               as its rows up to that; a bar
--                                               down its right side shows how
--                                               far, when there is further
--
-- Any widget may also have `on_click = function(node) end`, which makes it
-- one that can be clicked, and focused (see Input). The widgets that take
-- input are those, and buttons, checkboxes, sliders, menus and fields.
--
-- `pad` is room left inside a row's, a column's or a stack's edges. A colour
-- is {r, g, b, a}, each from 0 to 1, as it is picked (the host's, see
-- docs/interface.md); a is 1 if it is left out. Sizes are points (see the
-- host); text sizes are points to the em. Children later in a tree are drawn
-- over those before.
--
-- Windows:
--
--   local win = ui.window{ view = function() return widget end, ... }
--     x, y           where its top left is, in points from the picture's;
--                    or, without them,
--     anchor         where on the picture it is put: "top_left", "top",
--                    "top_right", "left", "center", "right", "bottom_left",
--                    "bottom" or "bottom_right"; "center" without one
--     margin         how far an anchored window is kept from the picture's
--                    edges
--     width, height  its size; without them, the size of what is in it
--     ground, pad    its colour, under what is in it, and room inside its
--                    edges
--     title          words for a bar along its top, by which it can be
--                    dragged
--     on_close       with a title, a button at its right that calls this
--                    with the window
--     level          which of two windows is drawn over the other: the
--                    higher; of two at one level, the one opened later
--     input          false for one the mouse goes through, such as a
--                    readout: it takes no input
--     modal          true for one that takes the keyboard and the gamepad
--                    while it is open, such as a menu
--     on_back        called with the window when Escape or the gamepad's
--                    east button is pressed while it is the modal window
--   win:open(), win:close(), win:is_open()
--   win:refresh()                               runs the view again
--   win:focus_first(key)                        gives the first of its
--                                               widgets that take input the
--                                               focus, and shows it: for one
--                                               just opened or turned to
--                                               another page, so that a
--                                               gamepad's button chooses at
--                                               once. Or the one with
--                                               that key, if one has it
--   win:move(x, y, width, height)               puts it elsewhere, or at
--                                               another size (nil keeps one)
--   win:box()                                   x, y, width, height
--
-- Input: the entry gives the toolkit each event from the player's devices
-- (docs/interface.md), from its own event function, and gives back what
-- the toolkit does, which says whether the interface took it:
--
--   event = function(e) return ui.event(e) end
--
--   - The mouse: a window under it that takes input takes its buttons and
--     its wheel. A button pressed there holds the mouse until it is let go,
--     and the window takes every move till then. The left button on a widget
--     that can be clicked presses it, and letting go over it clicks it; on a
--     slider it moves it; on a window's title it drags the window. The wheel
--     over a list scrolls it, and so does its bar: dragged by its thumb, or
--     pressed off the thumb, which brings the thumb's middle there to be
--     dragged from. Otherwise the mouse goes on to the game.
--   - The keyboard goes to a field with the focus, if there is one, which a
--     click on it gives it.
--   - Otherwise the keyboard and the gamepad go to the topmost modal window,
--     if one is open, and on to the game if none is. There Tab and Shift+Tab
--     move the focus through its widgets that take input, in order, and the
--     arrow keys and the D-pad move it to the nearest that way, or left and
--     right move the slider or step the menu focused. Return, Space and the
--     south button click the one focused, and Escape and the east button
--     call the window's on_back.
--
-- A widget knows how it stands in its state (ui.state): `hovered` while the
-- mouse is over it or over what is in it, `pressed` while it is held down
-- with the mouse over it, and `focused` while it has the focus. A list has
-- `bar` while the mouse is over its bar or holds it. The toolkit
-- marks them; a widget looks at them as it is drawn. The focus is shown only
-- when the keyboard or the gamepad last moved it.
--
-- ui.theme holds how widgets and windows look when they are not told.
--
-- And for a script's own use:
--
--   ui.measure(words, size)                     how wide a line of text is,
--                                               kept once asked
--   ui.lay_out(tree, x, y, width, height)       lays a tree out in a box, as
--                                               a window does: each node gets
--                                               its x, y, w and h
--
-- Types, for scripts to name: ui.Node, the widgets' props (ui.ButtonProps
-- and the rest), ui.Window and ui.WindowProps, ui.State and ui.Color.

local host = require("@host")

export type Color = host.Color
-- What tells the children of a row, a column, a stack or a list apart.
export type Key = string | number

-- What a widget remembers between refreshes, and how it stands (see Input).
export type State = {
    hovered: boolean?,
    pressed: boolean?,
    focused: boolean?,
    bar: boolean?,
    -- A slider's value while it is moved; which half of a menu was pressed;
    -- a field's text, its cursor and how far it is scrolled while it is typed
    -- in; how far a list is scrolled.
    value: number?,
    back: boolean?,
    edit: string?,
    cursor: number?,
    offset: number?,
    scroll: number?,
}

-- A widget in a tree: what it was given, and what the toolkit keeps of it.
export type Node = {
    kind: string,
    state: State,
    -- Its box, laid out, and the size it would have.
    x: number,
    y: number,
    w: number,
    h: number,
    nw: number,
    nh: number,
    parent: Node?,
    children: { Node }?,
    -- As it was given.
    key: Key?,
    width: number?,
    height: number?,
    max_height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    gap: number?,
    pad: number?,
    left: number?,
    top: number?,
    text: string,
    size: number?,
    color: Color?,
    align: string?,
    outline: host.Outline?,
    shadow: host.Shadow?,
    glow: host.Glow?,
    disabled: boolean?,
    checked: boolean?,
    value: number?,
    min: number?,
    max: number?,
    step: number?,
    choices: { string }?,
    selected: number?,
    secret: boolean?,
    on_click: ((Node) -> ())?,
    -- The toolkit's own, for widgets that take input: see below.
    focusable: boolean?,
    typing: boolean?,
    press: ((Node, number, number) -> ())?,
    drag: ((Node, number, number) -> ())?,
    release: ((Node) -> ())?,
    focus: ((Node) -> ())?,
    handle_key: ((Node, host.Event) -> boolean)?,
    blur: ((Node) -> ())?,
    words_width: number?,
    content: number?,
}

-- What each kind of widget may be given: what every widget may (Common),
-- and what its kind may. Each is written out whole, since Luau checks a
-- table given against an intersection of table types less well.
export type Common = {
    key: Key?,
    width: number?,
    height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    left: number?,
    top: number?,
    disabled: boolean?,
    on_click: ((Node) -> ())?,
}
export type GroupProps = {
    key: Key?,
    width: number?,
    height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    left: number?,
    top: number?,
    disabled: boolean?,
    on_click: ((Node) -> ())?,
    gap: number?,
    pad: number?,
    [number]: Node,
}
export type ListProps = {
    key: Key?,
    width: number?,
    height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    left: number?,
    top: number?,
    disabled: boolean?,
    on_click: ((Node) -> ())?,
    gap: number?,
    max_height: number?,
    [number]: Node,
}
export type TextProps = {
    key: Key?,
    width: number?,
    height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    left: number?,
    top: number?,
    disabled: boolean?,
    on_click: ((Node) -> ())?,
    [number]: string,
    text: string?,
    size: number?,
    color: Color?,
    align: ("left" | "center" | "right")?,
    outline: host.Outline?,
    shadow: host.Shadow?,
    glow: host.Glow?,
}
export type ButtonProps = {
    key: Key?,
    width: number?,
    height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    left: number?,
    top: number?,
    disabled: boolean?,
    on_click: ((Node) -> ())?,
    [number]: string,
    text: string?,
    size: number?,
    color: Color?,
}
export type CheckboxProps = {
    key: Key?,
    width: number?,
    height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    left: number?,
    top: number?,
    disabled: boolean?,
    on_click: ((Node) -> ())?,
    [number]: string,
    text: string?,
    size: number?,
    color: Color?,
    checked: boolean?,
    on_change: ((boolean) -> ())?,
}
export type SliderProps = {
    key: Key?,
    width: number?,
    height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    left: number?,
    top: number?,
    disabled: boolean?,
    on_click: ((Node) -> ())?,
    value: number?,
    min: number?,
    max: number?,
    step: number?,
    on_change: ((number) -> ())?,
    on_release: ((number) -> ())?,
}
export type MenuProps = {
    key: Key?,
    width: number?,
    height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    left: number?,
    top: number?,
    disabled: boolean?,
    on_click: ((Node) -> ())?,
    choices: { string }?,
    selected: number?,
    size: number?,
    color: Color?,
    on_change: ((number, string) -> ())?,
}
export type FieldProps = {
    key: Key?,
    width: number?,
    height: number?,
    fill: boolean?,
    fill_across: boolean?,
    ground: Color?,
    left: number?,
    top: number?,
    disabled: boolean?,
    on_click: ((Node) -> ())?,
    text: string?,
    size: number?,
    color: Color?,
    on_commit: ((string) -> ())?,
    on_edit: ((string) -> ())?,
    -- Whether what is typed is not to be seen: a star is drawn for each
    -- letter.
    secret: boolean?,
}

-- A window, as ui.window makes it: what it was given, what the toolkit keeps
-- of it, and what can be done with it.
export type WindowProps = {
    view: (() -> Node)?,
    x: number?,
    y: number?,
    anchor: string?,
    margin: number?,
    width: number?,
    height: number?,
    ground: Color?,
    pad: number?,
    title: string?,
    on_close: ((Window) -> ())?,
    level: number?,
    input: boolean?,
    modal: boolean?,
    on_back: ((Window) -> ())?,
}
export type Window = {
    view: (() -> Node)?,
    x: number?,
    y: number?,
    anchor: string,
    margin: number?,
    width: number?,
    height: number?,
    ground: Color?,
    pad: number?,
    title: string?,
    on_close: ((Window) -> ())?,
    level: number?,
    input: boolean?,
    modal: boolean?,
    on_back: ((Window) -> ())?,
    -- When it was opened, if it is open; what it shows; where it is.
    order: number?,
    tree: Node,
    box_x: number,
    box_y: number,
    box_w: number,
    box_h: number,
    close_hovered: boolean?,
    open: (self: Window) -> (),
    close: (self: Window) -> (),
    is_open: (self: Window) -> boolean,
    refresh: (self: Window) -> (),
    move: (self: Window, x: number?, y: number?, width: number?, height: number?) -> (),
    box: (self: Window) -> (number, number, number, number),
    lay_out: (self: Window) -> (),
    title_height: (self: Window) -> number,
    close_box: (self: Window) -> (number, number, number, number),
    draw: (self: Window) -> (),
    focus_first: (self: Window, key: (string | number)?) -> (),
}

local ui = {}

ui.theme = {
    text = { size = 14, color = { 0.92, 0.92, 0.9 } },
    dim = { 0.55, 0.57, 0.6 },
    gap = 4,
    accent = { 0.36, 0.6, 0.93 },
    focus = { 0.6, 0.78, 1 },
    control = {
        height = 26,
        pad = 10,
        least = 64,
        ground = { 0.18, 0.2, 0.24 },
        hovered = { 0.24, 0.27, 0.32 },
        pressed = { 0.12, 0.13, 0.16 },
        disabled = { 0.13, 0.14, 0.16 },
    },
    checkbox = { box = 16, gap = 8 },
    slider = { width = 160, track = 4, thumb = 12 },
    menu = { least = 120, arrow = 22 },
    field = { width = 180, ground = { 0.04, 0.05, 0.06 }, cursor = 1 },
    -- A list's bar is drawn `bar` wide, and takes the mouse `grab` wide.
    list = {
        height = 160,
        bar = 4,
        grab = 12,
        step = 40,
        track = { 1, 1, 1, 0.06 },
        thumb = { 1, 1, 1, 0.32 },
        hovered = { 1, 1, 1, 0.5 },
        held = { 1, 1, 1, 0.7 },
    },
    window = {
        ground = { 0.07, 0.08, 0.1, 0.97 },
        pad = 8,
        margin = 8,
        level = 10,
        title = { size = 14, height = 28, ground = { 0.13, 0.14, 0.17 } },
    },
}

-- ---- Measuring ----

local widths: { [number]: { [string]: number } } = {}
local widths_count = 0
local lines: { [number]: { ascent: number, descent: number } } = {}

-- How wide `words` are at `size`: asked of the host once and kept.
function ui.measure(words: string, size: number): number
    if widths_count > 4096 then
        widths, widths_count = {}, 0
    end
    local at_size = widths[size]
    if not at_size then
        at_size = {}
        widths[size] = at_size
    end
    local width = at_size[words]
    if not width then
        width = host.measure(words, size)
        at_size[words] = width
        widths_count += 1
    end
    return width
end

-- How far a line of text at `size` reaches above its baseline and below it.
local function line_of(size: number): (number, number)
    local line = lines[size]
    if not line then
        local ascent, descent = host.get_metrics(size)
        line = { ascent = ascent, descent = descent }
        lines[size] = line
    end
    return line.ascent, line.descent
end

-- ---- Widgets ----

-- A node of a kind, with what it was given: everything in `props` but its
-- list of children or words.
local function widget(kind: string, props: any): Node
    local node: Node = { kind = kind, state = {}, x = 0, y = 0, w = 0, h = 0, nw = 0, nh = 0, text = "" }
    if props then
        for k, v in props do
            if type(k) ~= "number" then
                (node :: any)[k] = v
            end
        end
    end
    return node
end

-- A row, a column, a stack or a list, with its children: those in `props`
-- that are not false.
local function group(kind: string, props: any): Node
    local node = widget(kind, props)
    local children: { Node } = {}
    if props then
        for _, child in ipairs(props) do
            if child then
                table.insert(children, child :: Node)
            end
        end
    end
    node.children = children
    return node
end

-- A widget whose words may be given first, or as `text`.
local function worded(kind: string, props: any): Node
    if type(props) == "string" then
        props = { props }
    end
    local node = widget(kind, props)
    node.text = tostring(if props then props.text or props[1] or "" else "")
    return node
end

function ui.row(props: GroupProps?): Node
    return group("row", props)
end

function ui.column(props: GroupProps?): Node
    return group("column", props)
end

function ui.stack(props: GroupProps?): Node
    return group("stack", props)
end

function ui.list(props: ListProps?): Node
    return group("list", props)
end

function ui.text(props: TextProps | string): Node
    return worded("text", props)
end

function ui.space(props: Common?): Node
    return widget("space", props)
end

-- What a node remembers between refreshes.
function ui.state(node: Node): State
    return node.state
end

-- ---- Layout ----
--
-- measure(node) gives each node its natural size, from its children up;
-- arrange(node, x, y, w, h) gives it its box, from the top down.

local natural: { [string]: (Node) -> (number, number) } = {}

local function line_height(size: number): number
    local ascent, descent = line_of(size)
    return math.ceil(ascent + descent)
end

natural.text = function(node: Node): (number, number)
    local size = node.size or ui.theme.text.size
    local words_width = ui.measure(node.text, size)
    node.words_width = words_width
    return node.width or math.ceil(words_width), node.height or line_height(size)
end

natural.space = function(node: Node): (number, number)
    return node.width or 0, node.height or 0
end

local function measure(node: Node): (number, number)
    local of = natural[node.kind]
    if of then
        node.nw, node.nh = of(node)
        return node.nw, node.nh
    end
    local children = node.children or {}
    local pad = node.pad or 0
    local w, h = 0, 0
    if node.kind == "stack" then
        for _, child in children do
            local cw, ch = measure(child)
            w = math.max(w, (child.left or 0) + cw)
            h = math.max(h, (child.top or 0) + ch)
        end
    else
        local along_x = node.kind == "row"
        local gap = node.gap or (if node.kind == "list" then 0 else ui.theme.gap)
        for i, child in children do
            local cw, ch = measure(child)
            local along, across = if along_x then cw else ch, if along_x then ch else cw
            local space = if i > 1 then gap else 0
            if along_x then
                w += along + space
                h = math.max(h, across)
            else
                h += along + space
                w = math.max(w, across)
            end
        end
    end
    if node.kind == "list" then
        -- What the rows come to, for scrolling; the list is its own height.
        node.content = h
        local most = node.max_height
        local high = node.height or (if most then math.min(h, most) else ui.theme.list.height)
        node.nw, node.nh = node.width or (w + ui.theme.list.grab), high
        return node.nw, node.nh
    end
    node.nw, node.nh = node.width or (w + 2 * pad), node.height or (h + 2 * pad)
    return node.nw, node.nh
end

-- Gives a node its box, its edges on whole points.
local function place(node: Node, x: number, y: number, w: number, h: number)
    local left, top = math.round(x), math.round(y)
    node.x, node.y = left, top
    node.w, node.h = math.round(x + w) - left, math.round(y + h) - top
end

-- How far a list is scrolled, kept within its rows.
local function scrolled(list: Node): number
    local most = math.max(0, (list.content or 0) - list.h)
    local scroll = math.clamp(list.state.scroll or 0, 0, most)
    list.state.scroll = scroll
    return scroll
end

-- The thumb of the bar of a list with more rows than show: its top, and how
-- long it is.
local function thumb_of(list: Node): (number, number)
    local content = list.content or 0
    local length = math.min(list.h, math.max(ui.theme.list.bar * 4, list.h * list.h / content))
    return list.y + (list.h - length) * scrolled(list) / (content - list.h), length
end

local function arrange(node: Node, left_at: number, top_at: number, width: number, height: number)
    place(node, left_at, top_at, width, height)
    local children = node.children
    if not children then
        return
    end
    -- Inside its pad.
    local pad = node.pad or 0
    local x: number, y: number = node.x + pad, node.y + pad
    local w: number, h: number = math.max(0, node.w - 2 * pad), math.max(0, node.h - 2 * pad)
    for _, child in children do
        child.parent = node
    end
    if node.kind == "stack" then
        for _, child in children do
            local left, top = child.left or 0, child.top or 0
            if child.fill then
                arrange(child, x + left, y + top, w - left, h - top)
            else
                arrange(child, x + left, y + top, child.nw, child.nh)
            end
        end
        return
    end
    if node.kind == "list" then
        -- Its rows down a column as wide as the list less its bar, moved up
        -- by how far it is scrolled.
        local at = y - scrolled(node)
        local gap = node.gap or 0
        local across = w - ui.theme.list.grab
        for _, child in children do
            arrange(child, x, at, across, child.nh)
            at += child.nh + gap
        end
        return
    end
    local along_x = node.kind == "row"
    local gap = node.gap or ui.theme.gap
    local total, fills = 0, 0
    for i, child in children do
        total += (if along_x then child.nw else child.nh) + (if i > 1 then gap else 0)
        if child.fill then
            fills += 1
        end
    end
    local room = (if along_x then w else h) - total
    local share = if fills > 0 then math.max(0, room) / fills else 0
    local at = 0
    for _, child in children do
        local size = (if along_x then child.nw else child.nh) + (if child.fill then share else 0)
        if along_x then
            -- Across a row, a child is centred on the row's height unless it
            -- fills it.
            local ch = if child.fill_across then h else math.min(child.nh, h)
            arrange(child, x + at, y + (h - ch) / 2, size, ch)
        else
            -- Down a column, a child takes the column's width unless it says
            -- fill_across = false.
            local cw = if child.fill_across ~= false then w else math.min(child.nw, w)
            arrange(child, x, y + at, cw, size)
        end
        at += size + gap
    end
end

function ui.lay_out(tree: Node, x: number, y: number, width: number?, height: number?): Node
    measure(tree)
    arrange(tree, x, y, width or tree.nw, height or tree.nh)
    return tree
end

-- ---- Keeping state across refreshes ----

-- Whether every child has a key, and no two the same.
local function keyed(children: { Node }): boolean
    local seen: { [Key]: boolean } = {}
    for _, child in children do
        local key = child.key
        if key == nil or seen[key] then
            return false
        end
        seen[key] = true
    end
    return true
end

-- Gives the new tree the state of the nodes of the old one that kept their
-- place in it.
local function carry(old: Node?, new: Node)
    if old == nil or old.kind ~= new.kind or old.key ~= new.key then
        return
    end
    new.state = old.state
    local before, after = old.children, new.children
    if not (before and after) then
        return
    end
    if keyed(before) and keyed(after) then
        local was: { [Key]: Node } = {}
        for _, child in before do
            was[child.key :: Key] = child
        end
        for _, child in after do
            carry(was[child.key :: Key], child)
        end
    else
        for i, child in after do
            carry(before[i], child)
        end
    end
end

-- ---- Drawing ----

local drawers: { [string]: (Node) -> () } = {}
-- Whether the keyboard or the gamepad moved the focus last, which shows it.
local focus_shown = false

local function fill(x: number, y: number, w: number, h: number, color: Color)
    host.fill(x, y, x + w, y + h, color)
end

-- A line `thick` points wide just inside a box.
local function frame_box(x: number, y: number, w: number, h: number, thick: number, color: Color)
    fill(x, y, w, thick, color)
    fill(x, y + h - thick, w, thick, color)
    fill(x, y + thick, thick, h - 2 * thick, color)
    fill(x + w - thick, y + thick, thick, h - 2 * thick, color)
end

-- Words on a line centred down a box, from `x`, with effects under them
-- if they are given.
local function words(text: string, x: number, node: Node, size: number, color: Color, effects: host.Effects?)
    local ascent, descent = line_of(size)
    local baseline = node.y + (node.h - ascent - descent) / 2 + ascent
    host.draw_text(x, baseline, text, size, color, effects)
end

-- The effects a text node asks for, as host.draw_text takes them: nil for none.
local function effects_of(node: Node): host.Effects?
    if node.outline or node.shadow or node.glow then
        return { outline = node.outline, shadow = node.shadow, glow = node.glow }
    end
    return nil
end

-- How a control's ground looks as it stands.
local function control_ground(node: Node): Color
    local theme, state = ui.theme.control, node.state
    if node.disabled then
        return theme.disabled
    elseif state.pressed then
        return theme.pressed
    elseif state.hovered then
        return theme.hovered
    end
    return theme.ground
end

local function show_focus(node: Node)
    if focus_shown and node.state.focused then
        frame_box(node.x - 2, node.y - 2, node.w + 4, node.h + 4, 2, ui.theme.focus)
    end
end

local draw: (Node) -> ()

drawers.text = function(node: Node)
    local size = node.size or ui.theme.text.size
    local x = node.x
    local words_width = node.words_width or 0
    if node.align == "center" then
        x += (node.w - words_width) / 2
    elseif node.align == "right" then
        x += node.w - words_width
    end
    words(node.text, x, node, size, node.color or ui.theme.text.color, effects_of(node))
end

drawers.list = function(node: Node)
    local theme = ui.theme.list
    host.clip(node.x, node.y, node.x + node.w, node.y + node.h)
    for _, child in node.children or {} do
        if child.y < node.y + node.h and child.y + child.h > node.y then
            draw(child)
        end
    end
    host.unclip()
    local content = node.content or 0
    if content > node.h then
        local bar = theme.bar
        local x = node.x + node.w - bar
        fill(x, node.y, bar, node.h, theme.track)
        local top, length = thumb_of(node)
        local state = node.state
        local color = if not state.bar then theme.thumb elseif state.pressed then theme.held else theme.hovered
        fill(x, top, bar, length, color)
    end
end

draw = function(node: Node)
    if node.ground then
        fill(node.x, node.y, node.w, node.h, node.ground)
    end
    local drawer = drawers[node.kind]
    if drawer then
        drawer(node)
    else
        for _, child in node.children or {} do
            draw(child)
        end
    end
end

-- ---- Widgets that take input ----
--
-- Besides on_click, a widget may have, for the toolkit's own use:
--   focusable            it can take the focus
--   press(node, x, y)    the left button is pressed on it
--   drag(node, x, y)     the mouse moves while it holds it
--   release(node)        the button that pressed it is let go
--   focus(node)          it takes the focus
--   handle_key(node, e)  an event from the keyboard or the gamepad while it
--                        has the focus: true if it used it
--   typing               it takes the whole keyboard while it has the focus
--   blur(node)           it loses the focus

local function text_size(node: Node): number
    return node.size or ui.theme.text.size
end

local function text_color(node: Node): Color
    return if node.disabled then ui.theme.dim else node.color or ui.theme.text.color
end

local LEFT: { [string]: boolean } = { left = true, dpad_left = true }
local RIGHT: { [string]: boolean } = { right = true, dpad_right = true }

-- Whether an event moves something left (-1) or right (1), and which.
local function sideways(e: host.Event): number
    local name = if e.kind == "key_down" then e.name elseif e.kind == "pad_down" then e.name else nil
    return if name == nil then 0 elseif LEFT[name] then -1 elseif RIGHT[name] then 1 else 0
end

function ui.button(props: ButtonProps | string): Node
    local node = worded("button", props)
    node.focusable = true
    return node
end

natural.button = function(node: Node): (number, number)
    local theme = ui.theme.control
    local width = ui.measure(node.text, text_size(node)) + 2 * theme.pad
    return node.width or math.max(theme.least, math.ceil(width)), node.height or theme.height
end

drawers.button = function(node: Node)
    fill(node.x, node.y, node.w, node.h, control_ground(node))
    local size = text_size(node)
    words(node.text, node.x + (node.w - ui.measure(node.text, size)) / 2, node, size, text_color(node))
    show_focus(node)
end

function ui.checkbox(props: CheckboxProps): Node
    local node = worded("checkbox", props)
    local on_change, checked = props.on_change, props.checked
    node.on_click = function()
        if on_change then
            on_change(not checked)
        end
    end
    return node
end

natural.checkbox = function(node: Node): (number, number)
    local theme = ui.theme.checkbox
    local width = theme.box + theme.gap + ui.measure(node.text, text_size(node))
    return node.width or math.ceil(width), node.height or math.max(theme.box, line_height(text_size(node)))
end

drawers.checkbox = function(node: Node)
    local box = ui.theme.checkbox.box
    local top = node.y + math.round((node.h - box) / 2)
    fill(node.x, top, box, box, control_ground(node))
    if node.checked then
        fill(node.x + 4, top + 4, box - 8, box - 8, if node.disabled then ui.theme.dim else ui.theme.accent)
    end
    words(node.text, node.x + box + ui.theme.checkbox.gap, node, text_size(node), text_color(node))
    if focus_shown and node.state.focused then
        frame_box(node.x - 2, top - 2, box + 4, box + 4, 2, ui.theme.focus)
    end
end

-- A slider's value from where along it a point is, stepped.
local function slider_value(node: Node, x: number): number
    local theme = ui.theme.slider
    local least, most = node.min or 0, node.max or 1
    local along = math.clamp((x - node.x - theme.thumb / 2) / math.max(1, node.w - theme.thumb), 0, 1)
    local value = least + (most - least) * along
    local step = node.step or 0
    if step > 0 then
        value = least + math.round((value - least) / step) * step
    end
    return math.clamp(value, math.min(least, most), math.max(least, most))
end

function ui.slider(props: SliderProps?): Node
    local node = widget("slider", props)
    local on_change = if props then props.on_change else nil
    local on_release = if props then props.on_release else nil
    -- Moves it to a value, saying so if that changes it.
    local function slide(value: number)
        if node.state.value ~= value then
            node.state.value = value
            if on_change then
                on_change(value)
            end
        end
    end
    local function release()
        local value = node.state.value
        if on_release and value ~= nil then
            on_release(value)
        end
        node.state.value = nil
    end
    node.focusable = true
    node.press = function(_: Node, x: number)
        node.state.value = node.value
        slide(slider_value(node, x))
    end
    node.drag = function(_: Node, x: number)
        slide(slider_value(node, x))
    end
    node.release = function()
        release()
    end
    node.handle_key = function(_: Node, e: host.Event): boolean
        local way = sideways(e)
        if way == 0 or node.disabled then
            return false
        end
        local least, most = node.min or 0, node.max or 1
        local given = node.step or 0
        local step = if given > 0 then given else (most - least) / 20
        slide(math.clamp((node.value or least) + way * step, math.min(least, most), math.max(least, most)))
        release()
        return true
    end
    return node
end

natural.slider = function(node: Node): (number, number)
    return node.width or ui.theme.slider.width, node.height or ui.theme.control.height
end

drawers.slider = function(node: Node)
    local theme = ui.theme.slider
    local least, most = node.min or 0, node.max or 1
    local value = node.state.value or node.value or least
    local along = if most ~= least then math.clamp((value - least) / (most - least), 0, 1) else 0
    local middle = node.y + node.h / 2
    local track_top = math.round(middle - theme.track / 2)
    fill(node.x, track_top, node.w, theme.track, ui.theme.control.ground)
    local thumb_x = math.round(node.x + (node.w - theme.thumb) * along)
    local mark = if node.disabled then ui.theme.dim else ui.theme.accent
    fill(node.x, track_top, thumb_x - node.x, theme.track, mark)
    local thumb_top = math.round(middle - theme.thumb / 2)
    fill(thumb_x, thumb_top, theme.thumb, theme.thumb, control_ground(node))
    frame_box(thumb_x, thumb_top, theme.thumb, theme.thumb, 1, mark)
    show_focus(node)
end

function ui.menu(props: MenuProps?): Node
    local node = widget("menu", props)
    local on_change = if props then props.on_change else nil
    -- Steps it on by `way`, round from the last to the first.
    local function step(way: number)
        local choices = node.choices or {}
        if #choices == 0 or node.disabled then
            return
        end
        local index = ((node.selected or 1) - 1 + way) % #choices + 1
        if on_change then
            on_change(index, choices[index])
        end
    end
    node.focusable = true
    node.on_click = function()
        local back = node.state.back
        node.state.back = nil
        step(if back then -1 else 1)
    end
    node.press = function(_: Node, x: number)
        node.state.back = x < node.x + node.w / 2
    end
    node.handle_key = function(_: Node, e: host.Event): boolean
        local way = sideways(e)
        if way == 0 then
            return false
        end
        step(way)
        return true
    end
    return node
end

natural.menu = function(node: Node): (number, number)
    local theme = ui.theme.menu
    local widest = 0
    for _, choice in node.choices or {} do
        widest = math.max(widest, ui.measure(choice, text_size(node)))
    end
    return node.width or math.max(theme.least, math.ceil(widest) + 2 * theme.arrow), node.height or ui.theme.control.height
end

drawers.menu = function(node: Node)
    local theme = ui.theme.menu
    fill(node.x, node.y, node.w, node.h, control_ground(node))
    local size, color = text_size(node), text_color(node)
    local choice = (node.choices or {})[node.selected or 1] or ""
    words("‹", node.x + (theme.arrow - ui.measure("‹", size)) / 2, node, size, color)
    words("›", node.x + node.w - (theme.arrow + ui.measure("›", size)) / 2, node, size, color)
    words(choice, node.x + (node.w - ui.measure(choice, size)) / 2, node, size, color)
    show_focus(node)
end

-- Where the characters of UTF-8 text begin and end, as byte counts before a
-- place in it.
local function continues(text: string, at: number): boolean
    local byte = string.byte(text, at + 1)
    return byte ~= nil and byte >= 0x80 and byte < 0xC0
end

local function back_one(text: string, at: number): number
    if at <= 0 then
        return 0
    end
    at -= 1
    while at > 0 and continues(text, at) do
        at -= 1
    end
    return at
end

local function on_one(text: string, at: number): number
    if at >= #text then
        return #text
    end
    at += 1
    while at < #text and continues(text, at) do
        at += 1
    end
    return at
end

local focus_on: (Node?) -> ()
local focus_next: (Node, number) -> ()
local focus_first: (Window, (string | number)?) -> ()

function ui.field(props: FieldProps?): Node
    local node = widget("field", props)
    node.text = if props then props.text or "" else ""
    node.secret = if props then props.secret else nil
    local on_commit = if props then props.on_commit else nil
    local on_edit = if props then props.on_edit else nil
    -- Its text changed, while it is typed in.
    local function edited(text: string, cursor: number)
        node.state.edit, node.state.cursor = text, cursor
        if on_edit then
            on_edit(text)
        end
    end
    node.focusable = true
    node.typing = true
    node.press = function()
        focus_on(node)
    end
    node.focus = function()
        if node.state.edit == nil then
            node.state.edit, node.state.cursor = node.text, #node.text
            host.set_text_input(true)
        end
    end
    node.blur = function()
        local state = node.state
        local text = state.edit
        state.edit, state.cursor, state.offset = nil, nil, nil
        host.set_text_input(false)
        if text ~= nil then
            -- What was typed is what the field holds from now on, whether
            -- or not whoever made it does anything about it.
            node.text = text
            if on_commit then
                on_commit(text)
            end
        end
    end
    node.handle_key = function(_: Node, e: host.Event): boolean
        local state = node.state
        local text, cursor = state.edit or node.text, state.cursor or #node.text
        if state.edit == nil then
            state.edit, state.cursor = text, cursor
            host.set_text_input(true)
        end
        if e.kind == "text" then
            edited(string.sub(text, 1, cursor) .. e.text .. string.sub(text, cursor + 1), cursor + #e.text)
        elseif e.kind ~= "key_down" then
            return true
        elseif e.name == "backspace" and cursor > 0 then
            local from = back_one(text, cursor)
            edited(string.sub(text, 1, from) .. string.sub(text, cursor + 1), from)
        elseif e.name == "delete" and cursor < #text then
            edited(string.sub(text, 1, cursor) .. string.sub(text, on_one(text, cursor) + 1), cursor)
        elseif e.name == "left" then
            state.cursor = back_one(text, cursor)
        elseif e.name == "right" then
            state.cursor = on_one(text, cursor)
        elseif e.name == "home" then
            state.cursor = 0
        elseif e.name == "end" then
            state.cursor = #text
        elseif e.name == "tab" then
            focus_next(node, if e.shift then -1 else 1)
        elseif e.name == "return" or e.name == "keypad_enter" then
            focus_on(nil)
        elseif e.name == "escape" then
            state.edit = nil
            focus_on(nil)
        end
        return true
    end
    return node
end

natural.field = function(node: Node): (number, number)
    return node.width or ui.theme.field.width, node.height or ui.theme.control.height
end

drawers.field = function(node: Node)
    local theme, state = ui.theme.field, node.state
    fill(node.x, node.y, node.w, node.h, theme.ground)
    local edit = state.edit
    frame_box(node.x, node.y, node.w, node.h, 1, if edit ~= nil then ui.theme.accent else control_ground(node))
    local size, pad = text_size(node), ui.theme.control.pad / 2
    local text = edit or node.text
    -- What is secret is shown as a star for each letter, and so is what
    -- comes before the cursor.
    local before = if edit ~= nil then string.sub(edit, 1, state.cursor or #edit) else ""
    if node.secret then
        text = string.rep("*", utf8.len(text) or #text)
        before = string.rep("*", utf8.len(before) or #before)
    end
    local room = node.w - 2 * pad
    -- Scrolled along so that the cursor is always in the box.
    local offset = state.offset or 0
    local cursor_x = 0
    if edit ~= nil then
        cursor_x = ui.measure(before, size)
        offset = math.max(0, math.clamp(offset, cursor_x - room + theme.cursor, cursor_x))
        state.offset = offset
    end
    host.clip(node.x + pad, node.y, node.x + node.w - pad, node.y + node.h)
    words(text, node.x + pad - offset, node, size, text_color(node))
    host.unclip()
    if edit ~= nil then
        local ascent, descent = line_of(size)
        local top = node.y + (node.h - ascent - descent) / 2
        fill(math.round(node.x + pad + cursor_x - offset), top, theme.cursor, ascent + descent, ui.theme.text.color)
    end
    show_focus(node)
end

-- ---- Windows ----

-- What a window holds let go of as it closes (see Input).
local let_go: (Window) -> ()

-- Windows open, in the order they were opened; and the picture's size.
local open: { Window } = {}
local opened = 0
local picture_width, picture_height = 0, 0

-- Where an anchor puts a window, as fractions of the room around it.
local ANCHORS: { [string]: { number } } = {
    top_left = { 0, 0 },
    top = { 0.5, 0 },
    top_right = { 1, 0 },
    left = { 0, 0.5 },
    center = { 0.5, 0.5 },
    right = { 1, 0.5 },
    bottom_left = { 0, 1 },
    bottom = { 0.5, 1 },
    bottom_right = { 1, 1 },
}

local function is_open(self: Window): boolean
    return self.order ~= nil
end

-- How high the window's title bar is: none without a title.
local function title_height(self: Window): number
    return if self.title then ui.theme.window.title.height else 0
end

-- The window's box, worked out again: its size from what it says or from
-- what is in it, and its place from what it says or from its anchor.
local function lay_out(self: Window)
    local tree = self.tree
    local theme = ui.theme.window
    local pad = self.pad or theme.pad
    local title = self:title_height()
    local nw, nh = measure(tree)
    local w = self.width or (nw + 2 * pad)
    local h = self.height or (nh + 2 * pad + title)
    if self.title then
        local least = ui.measure(self.title, theme.title.size) + 2 * pad + (if self.on_close then title else 0)
        w = math.max(w, math.ceil(least))
    end
    local given_x, given_y = self.x, self.y
    local x: number, y: number
    if given_x ~= nil and given_y ~= nil then
        x, y = given_x, given_y
    else
        local anchor = ANCHORS[self.anchor]
        local margin = self.margin or theme.margin
        x = margin + (picture_width - 2 * margin - w) * anchor[1]
        y = margin + (picture_height - 2 * margin - h) * anchor[2]
    end
    self.box_x, self.box_y = math.round(x), math.round(y)
    self.box_w, self.box_h = math.round(w), math.round(h)
    arrange(tree, self.box_x + pad, self.box_y + title + pad, self.box_w - 2 * pad, self.box_h - title - 2 * pad)
end

local function refresh(self: Window)
    if not self:is_open() then
        return
    end
    local tree = if self.view then self.view() else ui.space({})
    carry(self.tree, tree)
    self.tree = tree
    self:lay_out()
end

local function open_window(self: Window)
    if self:is_open() then
        return
    end
    opened += 1
    self.order = opened
    table.insert(open, self)
    self:refresh()
end

local function close(self: Window)
    if table.find(open, self) == nil then
        return
    end
    let_go(self)
    -- Let go of, it may have closed itself.
    local at = table.find(open, self)
    if at then
        table.remove(open, at)
    end
    self.order = nil
end

local function move(self: Window, x: number?, y: number?, width: number?, height: number?)
    self.x, self.y = x, y
    self.width, self.height = width or self.width, height or self.height
    if self:is_open() then
        self:lay_out()
    end
end

local function box(self: Window): (number, number, number, number)
    return self.box_x, self.box_y, self.box_w, self.box_h
end

-- Where the window's close button is: a square at the right of its title.
local function close_box(self: Window): (number, number, number, number)
    local size = self:title_height()
    return self.box_x + self.box_w - size, self.box_y, size, size
end

local function draw_window(self: Window)
    local theme = ui.theme.window
    fill(self.box_x, self.box_y, self.box_w, self.box_h, self.ground or theme.ground)
    local title = self.title
    if title then
        local bar = theme.title
        local height = self:title_height()
        fill(self.box_x, self.box_y, self.box_w, height, bar.ground)
        local ascent, descent = line_of(bar.size)
        local baseline = self.box_y + (height - ascent - descent) / 2 + ascent
        host.draw_text(self.box_x + (self.pad or theme.pad), baseline, title, bar.size, ui.theme.text.color)
        if self.on_close then
            local x, y, w, h = self:close_box()
            if self.close_hovered then
                fill(x, y, w, h, ui.theme.control.hovered)
            end
            local mark = "×"
            host.draw_text(x + (w - ui.measure(mark, bar.size)) / 2, baseline, mark, bar.size, ui.theme.text.color)
        end
    end
    draw(self.tree)
end

function ui.window(props: WindowProps): Window
    local anchor = props.anchor or "center"
    if props.x == nil and ANCHORS[anchor] == nil then
        error(`ui.window: "{anchor}" is not an anchor`, 2)
    end
    return {
        view = props.view,
        x = props.x,
        y = props.y,
        anchor = anchor,
        margin = props.margin,
        width = props.width,
        height = props.height,
        ground = props.ground,
        pad = props.pad,
        title = props.title,
        on_close = props.on_close,
        level = props.level,
        input = props.input,
        modal = props.modal,
        on_back = props.on_back,
        order = nil,
        tree = widget("space", nil),
        box_x = 0,
        box_y = 0,
        box_w = 0,
        box_h = 0,
        close_hovered = nil,
        open = open_window,
        close = close,
        is_open = is_open,
        refresh = refresh,
        move = move,
        box = box,
        lay_out = lay_out,
        title_height = title_height,
        close_box = close_box,
        draw = draw_window,
        focus_first = function(self: Window, key: (string | number)?)
            focus_first(self, key)
        end,
    }
end

-- Windows open, the one drawn first first.
local function bottom_up(): { Window }
    local order = table.clone(open)
    table.sort(order, function(a: Window, b: Window): boolean
        local la, lb = a.level or ui.theme.window.level, b.level or ui.theme.window.level
        if la ~= lb then
            return la < lb
        end
        return (a.order or 0) < (b.order or 0)
    end)
    return order
end

-- ---- Input ----

-- What holds the mouse while a button is held: the button, the window it
-- was pressed in, and what in it: a node, the title being dragged from
-- (dx, dy), the close button, or the bar of the list that is the node, by
-- its thumb dy down from the thumb's top.
type Held = {
    button: string,
    win: Window,
    node: Node?,
    drag: boolean?,
    close: boolean?,
    bar: boolean?,
    dx: number,
    dy: number,
}

-- Where the mouse is, if it has been seen; what holds it, if anything does;
-- and the states marked hovered and focused.
local mouse_x: number?, mouse_y: number? = nil, nil
local held: Held? = nil
local hovered: { State } = {}
local focused: State? = nil

local function inside(x: number, y: number, left: number, top: number, w: number, h: number): boolean
    return x >= left and y >= top and x < left + w and y < top + h
end

local function over(node: Node, x: number, y: number): boolean
    return inside(x, y, node.x, node.y, node.w, node.h)
end

-- The topmost window open that takes input and is under a point.
local function window_at(x: number, y: number): Window?
    local order = bottom_up()
    for i = #order, 1, -1 do
        local win = order[i]
        if win.input ~= false and inside(x, y, win.box_x, win.box_y, win.box_w, win.box_h) then
            return win
        end
    end
    return nil
end

-- The nodes under a point, from the window's tree down to the deepest: of
-- children over each other, the one drawn last.
local function path_at(win: Window, x: number, y: number): { Node }
    local path: { Node } = {}
    local node: Node? = win.tree
    while node and over(node, x, y) do
        table.insert(path, node)
        local next_node: Node? = nil
        local children = node.children
        if children then
            for i = #children, 1, -1 do
                if over(children[i], x, y) then
                    next_node = children[i]
                    break
                end
            end
        end
        node = next_node
    end
    return path
end

local function takes_input(node: Node): boolean
    return (node.on_click ~= nil or node.focusable == true) and not node.disabled
end

local function pressable_in(path: { Node }): Node?
    for i = #path, 1, -1 do
        if takes_input(path[i]) then
            return path[i]
        end
    end
    return nil
end

-- The list whose bar is under a point, of the nodes under it: one with more
-- rows than show, and the outermost, its bar being drawn over what is in it.
local function bar_at(path: { Node }, x: number): Node?
    for _, node in path do
        if node.kind == "list" and (node.content or 0) > node.h and x >= node.x + node.w - ui.theme.list.grab then
            return node
        end
    end
    return nil
end

-- Marks what is under the mouse hovered, and nothing else; and a list's bar
-- under it or held by it.
local function hover()
    for _, state in hovered do
        state.hovered = nil
        state.bar = nil
    end
    hovered = {}
    for _, win in open do
        win.close_hovered = nil
    end
    local x, y = mouse_x, mouse_y
    if x == nil or y == nil then
        return
    end
    if held then
        local list = held.node
        if held.bar and list then
            list.state.bar = true
            table.insert(hovered, list.state)
        end
        return
    end
    local win = window_at(x, y)
    if win then
        if win.title and win.on_close and inside(x, y, win:close_box()) then
            win.close_hovered = true
        end
        local path = path_at(win, x, y)
        for _, node in path do
            node.state.hovered = true
            table.insert(hovered, node.state)
        end
        local list = bar_at(path, x)
        if list then
            list.state.bar = true
        end
    end
end

-- The topmost modal window open.
local function modal_window(): Window?
    local order = bottom_up()
    for i = #order, 1, -1 do
        if order[i].modal then
            return order[i]
        end
    end
    return nil
end

-- The widgets of a tree that take input, in order.
local function inputs(node: Node, list: { Node }?): { Node }
    local found = list or {}
    if takes_input(node) then
        table.insert(found, node)
    end
    for _, child in node.children or {} do
        inputs(child, found)
    end
    return found
end

-- The node with the focus in a window, if it has it.
local function focused_in(win: Window): Node?
    if focused == nil then
        return nil
    end
    for _, node in inputs(win.tree) do
        if node.state == focused then
            return node
        end
    end
    return nil
end

-- The node with the focus, in any window open.
local function focused_node(): Node?
    for _, win in open do
        local node = focused_in(win)
        if node then
            return node
        end
    end
    return nil
end

-- Scrolls the lists a node is in until it shows.
local function reveal(node: Node)
    local child, list = node, node.parent
    while list do
        if list.kind == "list" then
            if child.y < list.y then
                list.state.scroll = scrolled(list) - (list.y - child.y)
            elseif child.y + child.h > list.y + list.h then
                list.state.scroll = scrolled(list) + (child.y + child.h - list.y - list.h)
            end
            arrange(list, list.x, list.y, list.w, list.h)
        end
        child, list = list, list.parent
    end
end

focus_on = function(node: Node?)
    local was = focused_node()
    if was == node and node ~= nil then
        return
    end
    if focused then
        focused.focused = nil
    end
    focused = if node then node.state else nil
    if was and was.blur then
        was.blur(was)
    end
    if node then
        node.state.focused = true
        reveal(node)
        if node.focus then
            node.focus(node)
        end
    end
end

-- The focus moved through a window's widgets in order, `step` on.
local function focus_along(win: Window, step: number)
    local list = inputs(win.tree)
    if #list == 0 then
        return
    end
    for i, node in list do
        if focused ~= nil and node.state == focused then
            focus_on(list[(i - 1 + step) % #list + 1])
            return
        end
    end
    focus_on(list[if step > 0 then 1 else #list])
end

-- The first of a window's widgets that take input given the focus, or the
-- one with that key, and shown to have it.
focus_first = function(win: Window, key: (string | number)?)
    focus_shown = true
    local list = inputs(win.tree)
    for _, node in list do
        if key ~= nil and node.key == key then
            focus_on(node)
            return
        end
    end
    focus_on(list[1])
end

-- The focus moved on from a node through the widgets of its window, or
-- taken away if it is in none.
focus_next = function(node: Node, step: number)
    for _, win in open do
        if table.find(inputs(win.tree), node) then
            focus_along(win, step)
            return
        end
    end
    focus_on(nil)
end

-- The focus moved to the nearest widget that way (dx, dy) from the one
-- focused: the nearest by how far it is that way and twice how far it is
-- aside.
local function focus_toward(win: Window, dx: number, dy: number)
    local list = inputs(win.tree)
    local from = focused_in(win)
    if from == nil then
        focus_on(list[1])
        return
    end
    local fx, fy = from.x + from.w / 2, from.y + from.h / 2
    local best: Node?, best_score = nil, math.huge
    for _, node in list do
        local ax, ay = node.x + node.w / 2 - fx, node.y + node.h / 2 - fy
        local ahead = ax * dx + ay * dy
        local aside = math.abs(ax * dy - ay * dx)
        if node ~= from and ahead > 0 then
            local score = ahead + 2 * aside
            if score < best_score then
                best, best_score = node, score
            end
        end
    end
    if best then
        focus_on(best)
    end
end

local function click(node: Node?)
    if node and node.on_click and not node.disabled then
        node.on_click(node)
    end
end

-- A window closing lets go of the mouse, if it holds it, as if its button
-- were let go away from what it pressed; and of the focus, as if a click
-- were made elsewhere, which keeps what a field has had typed in it.
let_go = function(win: Window)
    if held and held.win == win then
        local node = held.node
        held = nil
        if node then
            node.state.pressed = nil
            node.state.bar = nil
            if node.release then
                node.release(node)
            end
        end
    end
    if focused_in(win) then
        focus_on(nil)
    end
end

local KEY_MOVES: { [string]: { number } } = { up = { 0, -1 }, down = { 0, 1 }, left = { -1, 0 }, right = { 1, 0 } }
local PAD_MOVES: { [string]: { number } } = {
    dpad_up = { 0, -1 },
    dpad_down = { 0, 1 },
    dpad_left = { -1, 0 },
    dpad_right = { 1, 0 },
}
local KEY_CLICKS: { [string]: boolean } = { ["return"] = true, space = true, keypad_enter = true }

-- What a key or a gamepad's button does in the modal window.
local function command(win: Window, e: host.Event)
    local node = focused_in(win)
    if node and node.handle_key and node.handle_key(node, e) then
        return
    end
    if e.kind == "key_down" then
        local way = KEY_MOVES[e.name]
        if e.name == "tab" then
            focus_along(win, if e.shift then -1 else 1)
        elseif way then
            focus_toward(win, way[1], way[2])
        elseif KEY_CLICKS[e.name] and not e.repeated then
            click(node)
        elseif e.name == "escape" and win.on_back then
            win.on_back(win)
        end
    elseif e.kind == "pad_down" then
        local way = PAD_MOVES[e.name]
        if way then
            focus_toward(win, way[1], way[2])
        elseif e.name == "south" then
            click(node)
        elseif e.name == "east" and win.on_back then
            win.on_back(win)
        end
    end
end

-- Scrolls a list in a window to where its bar's thumb has its top at a
-- height. The window is laid out again, not the list alone: a list held
-- through a refresh is the one from before it, whose state the new one has.
local function slide_bar(win: Window, list: Node, top: number)
    local _, length = thumb_of(list)
    local along = (top - list.y) / math.max(1, list.h - length)
    list.state.scroll = math.round(along * ((list.content or 0) - list.h))
    win:lay_out()
end

-- The left button pressed in a window: on its title, to drag it or close
-- it; on a list's bar, to scroll it; or on what is in it.
local function press_in(win: Window, e: host.MouseDown)
    if win.title and e.y < win.box_y + win:title_height() then
        local closing = win.on_close ~= nil and inside(e.x, e.y, win:close_box())
        held = {
            button = e.name,
            win = win,
            drag = not closing,
            close = closing,
            dx = e.x - win.box_x,
            dy = e.y - win.box_y,
        }
        return
    end
    local path = path_at(win, e.x, e.y)
    local list = bar_at(path, e.x)
    if list then
        local top, length = thumb_of(list)
        local dy = if e.y >= top and e.y < top + length then e.y - top else length / 2
        held = { button = e.name, win = win, node = list, bar = true, dx = 0, dy = dy }
        list.state.pressed = true
        slide_bar(win, list, e.y - dy)
        return
    end
    local target = pressable_in(path)
    held = { button = e.name, win = win, node = target, dx = 0, dy = 0 }
    if target then
        target.state.pressed = true
        if target.press then
            target.press(target, e.x, e.y)
        end
    end
end

-- The mouse moved while a button holds it.
local function held_move(holding: Held, e: host.MouseMove)
    local node = holding.node
    if holding.drag then
        local win = holding.win
        local x = math.clamp(e.x - holding.dx, 40 - win.box_w, picture_width - 40)
        local y = math.clamp(e.y - holding.dy, 0, math.max(0, picture_height - win:title_height()))
        win:move(x, y)
    elseif node and holding.bar then
        slide_bar(holding.win, node, e.y - holding.dy)
    elseif node then
        node.state.pressed = over(node, e.x, e.y) or nil
        if node.drag then
            node.drag(node, e.x, e.y)
        end
    end
end

-- The button holding the mouse let go.
local function held_up(holding: Held, e: host.MouseUp)
    held = nil
    local win, node = holding.win, holding.node
    if holding.close then
        if win.on_close and inside(e.x, e.y, win:close_box()) then
            win.on_close(win)
        end
    elseif node then
        node.state.pressed = nil
        if node.release then
            node.release(node)
        end
        if over(node, e.x, e.y) and not holding.bar then
            click(node)
        end
    end
end

-- The wheel over a window: the deepest list under the mouse scrolled.
local function wheel(win: Window, x: number, y: number, e: host.Wheel)
    local path = path_at(win, x, y)
    for i = #path, 1, -1 do
        local list = path[i]
        if list.kind == "list" then
            list.state.scroll = scrolled(list) - e.y * ui.theme.list.step
            arrange(list, list.x, list.y, list.w, list.h)
            return
        end
    end
end

local function mouse_move(e: host.MouseMove): boolean
    mouse_x, mouse_y = e.x, e.y
    if held then
        held_move(held, e)
        return true
    end
    hover()
    return false
end

local function mouse_down(e: host.MouseDown): boolean
    mouse_x, mouse_y = e.x, e.y
    if held then
        return true
    end
    local win = window_at(e.x, e.y)
    local typing = focused_node()
    if typing and typing.typing and not (win and e.name == "left" and over(typing, e.x, e.y)) then
        focus_on(nil)
    end
    if win == nil then
        return false
    end
    focus_shown = false
    if e.name == "left" then
        press_in(win, e)
    else
        held = { button = e.name, win = win, dx = 0, dy = 0 }
    end
    hover()
    return true
end

local function mouse_up(e: host.MouseUp): boolean
    mouse_x, mouse_y = e.x, e.y
    if held == nil then
        return false
    end
    if held.button == e.name then
        held_up(held, e)
        hover()
    end
    return true
end

-- Gives the toolkit an event from the player's devices: true if the
-- interface takes it.
function ui.event(e: host.Event): boolean
    if e.kind == "mouse_move" then
        return mouse_move(e)
    elseif e.kind == "mouse_down" then
        return mouse_down(e)
    elseif e.kind == "mouse_up" then
        return mouse_up(e)
    elseif e.kind == "wheel" then
        local x, y = mouse_x, mouse_y
        local win = if x ~= nil and y ~= nil then window_at(x, y) else nil
        if win and x ~= nil and y ~= nil then
            wheel(win, x, y, e)
        end
        return win ~= nil
    end
    -- A field being typed in takes the whole keyboard.
    local typing = focused_node()
    if typing and typing.typing and typing.handle_key then
        if e.kind == "key_down" or e.kind == "text" then
            typing.handle_key(typing, e)
            return true
        elseif e.kind == "key_up" then
            return true
        end
    end
    if e.kind == "text" then
        return false
    end
    local win = modal_window()
    if win == nil then
        return false
    end
    if e.kind == "key_down" or e.kind == "pad_down" then
        focus_shown = true
    end
    command(win, e)
    return true
end

-- Whether two values are the same all through: tables by what they hold.
function ui.same(a: any, b: any): boolean
    if a == b then
        return true
    elseif type(a) ~= "table" or type(b) ~= "table" then
        return false
    end
    for key, value in a do
        if not ui.same(value, b[key]) then
            return false
        end
    end
    for key in b do
        if a[key] == nil then
            return false
        end
    end
    return true
end

-- Draws every window open over a picture `width` by `height` points, laying
-- each out again if the picture's size has changed.
function ui.frame(width: number, height: number)
    if width ~= picture_width or height ~= picture_height then
        picture_width, picture_height = width, height
        for _, win in open do
            win:lay_out()
        end
    end
    hover()
    for _, win in bottom_up() do
        win:draw()
    end
end

return ui
