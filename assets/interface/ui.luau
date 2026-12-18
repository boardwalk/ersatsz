-- The interface's toolkit: `local ui = require("ui")`.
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
--                                               host.text)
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
--                                               as its rows up to that
--
-- Any widget may also have `on_click = function(node) end`, which makes it
-- one that can be clicked, and focused (see Input). The widgets that take
-- input are those, and buttons, checkboxes, sliders, menus and fields.
--
-- `pad` is room left inside a row's, a column's or a stack's edges. A colour
-- is {r, g, b, a}, each from 0 to 1, as it is picked (the host's, see
-- src/interface/host.h); a is 1 if it is left out. Sizes are points (see the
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
--   win:move(x, y, width, height)               puts it elsewhere, or at
--                                               another size (nil keeps one)
--   win:box()                                   x, y, width, height
--
-- Input: the entry gives the toolkit each event from the player's devices
-- (src/interface/host.h), from its own event function, and gives back what
-- the toolkit does, which says whether the interface took it:
--
--   event = function(e) return ui.event(e) end
--
--   - The mouse: a window under it that takes input takes its buttons and
--     its wheel. A button pressed there holds the mouse until it is let go,
--     and the window takes every move till then. The left button on a widget
--     that can be clicked presses it, and letting go over it clicks it; on a
--     slider it moves it; on a window's title it drags the window. The wheel
--     over a list scrolls it. Otherwise the mouse goes on to the game.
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
-- with the mouse over it, and `focused` while it has the focus. The toolkit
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

local host = require("host")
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
    list = { height = 160, bar = 4, step = 40, track = { 1, 1, 1, 0.06 }, thumb = { 1, 1, 1, 0.32 } },
    window = {
        ground = { 0.07, 0.08, 0.1, 0.97 },
        pad = 8,
        margin = 8,
        level = 10,
        title = { size = 14, height = 28, ground = { 0.13, 0.14, 0.17 } },
    },
}

-- ---- Measuring ----

local widths, widths_count = {}, 0
local lines = {}

-- How wide `words` are at `size`: asked of the host once and kept.
function ui.measure(words, size)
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
local function line_of(size)
    local line = lines[size]
    if not line then
        local ascent, descent = host.metrics(size)
        line = { ascent = ascent, descent = descent }
        lines[size] = line
    end
    return line.ascent, line.descent
end

-- ---- Widgets ----

local function widget(kind, props, positional)
    local node = { kind = kind }
    for k, v in props do
        if type(k) ~= "number" then
            node[k] = v
        end
    end
    if positional then
        positional(node, props)
    end
    return node
end

local function children_of(node, props)
    node.children = {}
    for _, child in ipairs(props) do
        if child then
            table.insert(node.children, child)
        end
    end
end

-- A widget whose words may be given first, or as `text`.
local function worded(kind, props)
    if type(props) == "string" then
        props = { props }
    end
    return widget(kind, props or {}, function(node, p)
        node.text = tostring(node.text or p[1] or "")
    end)
end

function ui.row(props)
    return widget("row", props or {}, children_of)
end

function ui.column(props)
    return widget("column", props or {}, children_of)
end

function ui.stack(props)
    return widget("stack", props or {}, children_of)
end

function ui.list(props)
    return widget("list", props or {}, children_of)
end

function ui.text(props)
    return worded("text", props)
end

function ui.space(props)
    return widget("space", props or {})
end

-- The table a node remembers things in between refreshes.
function ui.state(node)
    node.state = node.state or {}
    return node.state
end

-- ---- Layout ----
--
-- measure(node) gives each node its natural size, from its children up;
-- arrange(node, x, y, w, h) gives it its box, from the top down.

local natural = {}

local function line_height(size)
    local ascent, descent = line_of(size)
    return math.ceil(ascent + descent)
end

function natural.text(node)
    local size = node.size or ui.theme.text.size
    node.words_width = ui.measure(node.text, size)
    return node.width or math.ceil(node.words_width), node.height or line_height(size)
end

function natural.space(node)
    return node.width or 0, node.height or 0
end

local function measure(node)
    local of = natural[node.kind]
    if of then
        node.nw, node.nh = of(node)
        return node.nw, node.nh
    end
    local pad = node.pad or 0
    local w, h = 0, 0
    if node.kind == "stack" then
        for _, child in node.children do
            local cw, ch = measure(child)
            w = math.max(w, (child.left or 0) + cw)
            h = math.max(h, (child.top or 0) + ch)
        end
    else
        local along_x = node.kind == "row"
        local gap = node.gap or (if node.kind == "list" then 0 else ui.theme.gap)
        for i, child in node.children do
            local cw, ch = measure(child)
            local along, across = if along_x then cw else ch, if along_x then ch else cw
            local before = if i > 1 then gap else 0
            if along_x then
                w += along + before
                h = math.max(h, across)
            else
                h += along + before
                w = math.max(w, across)
            end
        end
    end
    if node.kind == "list" then
        -- What the rows come to, for scrolling; the list is its own height.
        node.content = h
        local high = node.height
            or (if node.max_height then math.min(h, node.max_height) else ui.theme.list.height)
        node.nw, node.nh = node.width or (w + 2 * ui.theme.list.bar), high
        return node.nw, node.nh
    end
    node.nw, node.nh = node.width or (w + 2 * pad), node.height or (h + 2 * pad)
    return node.nw, node.nh
end

-- Gives a node its box, its edges on whole points.
local function place(node, x, y, w, h)
    local left, top = math.round(x), math.round(y)
    node.x, node.y = left, top
    node.w, node.h = math.round(x + w) - left, math.round(y + h) - top
end

-- How far a list is scrolled, kept within its rows.
local function scrolled(list)
    local state = ui.state(list)
    local most = math.max(0, (list.content or 0) - list.h)
    state.scroll = math.clamp(state.scroll or 0, 0, most)
    return state.scroll
end

local function arrange(node, x, y, w, h)
    place(node, x, y, w, h)
    if not node.children then
        return
    end
    local pad = node.pad or 0
    x, y, w, h = node.x + pad, node.y + pad, math.max(0, node.w - 2 * pad), math.max(0, node.h - 2 * pad)
    for _, child in node.children do
        child.parent = node
    end
    if node.kind == "stack" then
        for _, child in node.children do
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
        -- Its rows down a column as wide as the list less its scrollbar,
        -- moved up by how far it is scrolled.
        local at = y - scrolled(node)
        local gap = node.gap or 0
        local across = w - 2 * ui.theme.list.bar
        for _, child in node.children do
            arrange(child, x, at, across, child.nh)
            at += child.nh + gap
        end
        return
    end
    local along_x = node.kind == "row"
    local gap = node.gap or ui.theme.gap
    local total, fills = 0, 0
    for i, child in node.children do
        total += (if along_x then child.nw else child.nh) + (if i > 1 then gap else 0)
        if child.fill then
            fills += 1
        end
    end
    local room = (if along_x then w else h) - total
    local share = if fills > 0 then math.max(0, room) / fills else 0
    local at = 0
    for _, child in node.children do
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

function ui.lay_out(tree, x, y, width, height)
    measure(tree)
    arrange(tree, x, y, width or tree.nw, height or tree.nh)
    return tree
end

-- ---- Keeping state across refreshes ----

-- Whether every child has a key, and no two the same.
local function keyed(children)
    local seen = {}
    for _, child in children do
        if child.key == nil or seen[child.key] then
            return false
        end
        seen[child.key] = true
    end
    return true
end

-- Gives the new tree the state of the nodes of the old one that kept their
-- place in it.
local function carry(old, new)
    if old == nil or old.kind ~= new.kind or old.key ~= new.key then
        return
    end
    new.state = old.state
    if not (old.children and new.children) then
        return
    end
    if keyed(old.children) and keyed(new.children) then
        local was = {}
        for _, child in old.children do
            was[child.key] = child
        end
        for _, child in new.children do
            carry(was[child.key], child)
        end
    else
        for i, child in new.children do
            carry(old.children[i], child)
        end
    end
end

-- ---- Drawing ----

local drawers = {}
-- Whether the keyboard or the gamepad moved the focus last, which shows it.
local focus_shown = false

local function fill(x, y, w, h, color)
    host.fill(x, y, x + w, y + h, color)
end

-- A line `thick` points wide just inside a box.
local function outline(x, y, w, h, thick, color)
    fill(x, y, w, thick, color)
    fill(x, y + h - thick, w, thick, color)
    fill(x, y + thick, thick, h - 2 * thick, color)
    fill(x + w - thick, y + thick, thick, h - 2 * thick, color)
end

-- Words on a line centred down a box, from `x`, with effects under them
-- if they are given.
local function words(text, x, node, size, color, effects)
    local ascent, descent = line_of(size)
    local baseline = node.y + (node.h - ascent - descent) / 2 + ascent
    host.text(x, baseline, text, size, color, effects)
end

-- The effects a text node asks for, as host.text takes them: nil for none.
local function effects_of(node)
    if node.outline or node.shadow or node.glow then
        return { outline = node.outline, shadow = node.shadow, glow = node.glow }
    end
    return nil
end

-- How a control's ground looks as it stands.
local function control_ground(node)
    local theme, state = ui.theme.control, ui.state(node)
    if node.disabled then
        return theme.disabled
    elseif state.pressed then
        return theme.pressed
    elseif state.hovered then
        return theme.hovered
    end
    return theme.ground
end

local function show_focus(node)
    if focus_shown and ui.state(node).focused then
        outline(node.x - 2, node.y - 2, node.w + 4, node.h + 4, 2, ui.theme.focus)
    end
end

local draw

function drawers.text(node)
    local size = node.size or ui.theme.text.size
    local x = node.x
    if node.align == "center" then
        x += (node.w - node.words_width) / 2
    elseif node.align == "right" then
        x += node.w - node.words_width
    end
    words(node.text, x, node, size, node.color or ui.theme.text.color, effects_of(node))
end

function drawers.list(node)
    local theme = ui.theme.list
    host.clip(node.x, node.y, node.x + node.w, node.y + node.h)
    for _, child in node.children do
        if child.y < node.y + node.h and child.y + child.h > node.y then
            draw(child)
        end
    end
    host.unclip()
    if (node.content or 0) > node.h then
        local bar = theme.bar
        local x = node.x + node.w - bar
        fill(x, node.y, bar, node.h, theme.track)
        local length = math.max(bar * 4, node.h * node.h / node.content)
        local top = node.y + (node.h - length) * scrolled(node) / (node.content - node.h)
        fill(x, top, bar, length, theme.thumb)
    end
end

local function draw_children(node)
    if node.children then
        for _, child in node.children do
            draw(child)
        end
    end
end

draw = function(node)
    if node.ground then
        fill(node.x, node.y, node.w, node.h, node.ground)
    end
    local drawer = drawers[node.kind]
    if drawer then
        drawer(node)
    else
        draw_children(node)
    end
end

-- ---- Widgets that take input ----
--
-- Besides on_click, a widget may have, for the toolkit's own use:
--   focusable          it can take the focus
--   press(node, x, y)  the left button is pressed on it
--   drag(node, x, y)   the mouse moves while it holds it
--   release(node)      the button that pressed it is let go
--   handle_key(node, e) an event from the keyboard or the gamepad while it has
--                      the focus: true if it used it
--   typing             it takes the whole keyboard while it has the focus
--   blur(node)         it loses the focus

local function text_size(node)
    return node.size or ui.theme.text.size
end

local function text_color(node)
    return if node.disabled then ui.theme.dim else node.color or ui.theme.text.color
end

local LEFT = { left = true, dpad_left = true }
local RIGHT = { right = true, dpad_right = true }

-- Whether an event moves something left (-1) or right (1), and which.
local function sideways(e)
    if e.kind ~= "key_down" and e.kind ~= "pad_down" then
        return 0
    end
    return if LEFT[e.name] then -1 elseif RIGHT[e.name] then 1 else 0
end

function ui.button(props)
    local node = worded("button", props)
    node.focusable = true
    return node
end

function natural.button(node)
    local theme = ui.theme.control
    local width = ui.measure(node.text, text_size(node)) + 2 * theme.pad
    return node.width or math.max(theme.least, math.ceil(width)), node.height or theme.height
end

function drawers.button(node)
    fill(node.x, node.y, node.w, node.h, control_ground(node))
    local size = text_size(node)
    words(node.text, node.x + (node.w - ui.measure(node.text, size)) / 2, node, size, text_color(node))
    show_focus(node)
end

function ui.checkbox(props)
    local node = worded("checkbox", props)
    node.on_click = function()
        if node.on_change then
            node.on_change(not node.checked)
        end
    end
    return node
end

function natural.checkbox(node)
    local theme = ui.theme.checkbox
    local width = theme.box + theme.gap + ui.measure(node.text, text_size(node))
    return node.width or math.ceil(width), node.height or math.max(theme.box, line_height(text_size(node)))
end

function drawers.checkbox(node)
    local box = ui.theme.checkbox.box
    local top = node.y + math.round((node.h - box) / 2)
    fill(node.x, top, box, box, control_ground(node))
    if node.checked then
        fill(node.x + 4, top + 4, box - 8, box - 8, if node.disabled then ui.theme.dim else ui.theme.accent)
    end
    words(node.text, node.x + box + ui.theme.checkbox.gap, node, text_size(node), text_color(node))
    if focus_shown and ui.state(node).focused then
        outline(node.x - 2, top - 2, box + 4, box + 4, 2, ui.theme.focus)
    end
end

-- A slider's value from where along it a point is, stepped.
local function slider_value(node, x)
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

-- Moves a slider to a value, saying so if that changes it.
local function slide(node, value)
    local state = ui.state(node)
    if state.value ~= value then
        state.value = value
        if node.on_change then
            node.on_change(value)
        end
    end
end

function ui.slider(props)
    local node = widget("slider", props or {})
    node.focusable = true
    node.press = function(_, x)
        ui.state(node).value = node.value
        slide(node, slider_value(node, x))
    end
    node.drag = function(_, x)
        slide(node, slider_value(node, x))
    end
    node.release = function()
        local state = ui.state(node)
        if node.on_release and state.value ~= nil then
            node.on_release(state.value)
        end
        state.value = nil
    end
    node.handle_key = function(_, e)
        local way = sideways(e)
        if way == 0 or node.disabled then
            return false
        end
        local least, most = node.min or 0, node.max or 1
        local step = if (node.step or 0) > 0 then node.step else (most - least) / 20
        local value = math.clamp((node.value or least) + way * step, math.min(least, most), math.max(least, most))
        slide(node, value)
        node.release()
        return true
    end
    return node
end

function natural.slider(node)
    return node.width or ui.theme.slider.width, node.height or ui.theme.control.height
end

function drawers.slider(node)
    local theme = ui.theme.slider
    local least, most = node.min or 0, node.max or 1
    local value = ui.state(node).value or node.value or least
    local along = if most ~= least then math.clamp((value - least) / (most - least), 0, 1) else 0
    local middle = node.y + node.h / 2
    local track_top = math.round(middle - theme.track / 2)
    fill(node.x, track_top, node.w, theme.track, ui.theme.control.ground)
    local thumb_x = math.round(node.x + (node.w - theme.thumb) * along)
    fill(node.x, track_top, thumb_x - node.x, theme.track, if node.disabled then ui.theme.dim else ui.theme.accent)
    local thumb_top = math.round(middle - theme.thumb / 2)
    fill(thumb_x, thumb_top, theme.thumb, theme.thumb, control_ground(node))
    outline(thumb_x, thumb_top, theme.thumb, theme.thumb, 1, if node.disabled then ui.theme.dim else ui.theme.accent)
    show_focus(node)
end

-- Steps a menu on by `way`, round from the last to the first.
local function step_menu(node, way)
    local choices = node.choices or {}
    if #choices == 0 or node.disabled then
        return
    end
    local index = ((node.selected or 1) - 1 + way) % #choices + 1
    if node.on_change then
        node.on_change(index, choices[index])
    end
end

function ui.menu(props)
    local node = widget("menu", props or {})
    node.focusable = true
    node.on_click = function()
        local state = ui.state(node)
        local back = state.back
        state.back = nil
        step_menu(node, if back then -1 else 1)
    end
    node.press = function(_, x)
        ui.state(node).back = x < node.x + node.w / 2
    end
    node.handle_key = function(_, e)
        local way = sideways(e)
        if way == 0 then
            return false
        end
        step_menu(node, way)
        return true
    end
    return node
end

function natural.menu(node)
    local theme = ui.theme.menu
    local widest = 0
    for _, choice in node.choices or {} do
        widest = math.max(widest, ui.measure(tostring(choice), text_size(node)))
    end
    return node.width or math.max(theme.least, math.ceil(widest) + 2 * theme.arrow), node.height or ui.theme.control.height
end

function drawers.menu(node)
    local theme = ui.theme.menu
    fill(node.x, node.y, node.w, node.h, control_ground(node))
    local size, color = text_size(node), text_color(node)
    local choice = tostring((node.choices or {})[node.selected or 1] or "")
    words("‹", node.x + (theme.arrow - ui.measure("‹", size)) / 2, node, size, color)
    words("›", node.x + node.w - (theme.arrow + ui.measure("›", size)) / 2, node, size, color)
    words(choice, node.x + (node.w - ui.measure(choice, size)) / 2, node, size, color)
    show_focus(node)
end

-- Where the characters of UTF-8 text begin and end, as byte counts before a
-- place in it.
local function continues(text, at)
    local byte = string.byte(text, at + 1)
    return byte ~= nil and byte >= 0x80 and byte < 0xC0
end

local function before(text, at)
    if at <= 0 then
        return 0
    end
    at -= 1
    while at > 0 and continues(text, at) do
        at -= 1
    end
    return at
end

local function after(text, at)
    if at >= #text then
        return #text
    end
    at += 1
    while at < #text and continues(text, at) do
        at += 1
    end
    return at
end

-- A field's text changed, while it is typed in.
local function edited(node, text, cursor)
    local state = ui.state(node)
    state.edit, state.cursor = text, cursor
    if node.on_edit then
        node.on_edit(text)
    end
end

local focus_on
local focus_next

function ui.field(props)
    local node = widget("field", props or {})
    node.text = tostring(node.text or "")
    node.focusable = true
    node.typing = true
    node.press = function()
        focus_on(node)
    end
    node.blur = function()
        local state = ui.state(node)
        local text = state.edit
        state.edit, state.cursor, state.offset = nil, nil, nil
        host.text_input(false)
        if text ~= nil and node.on_commit then
            node.on_commit(text)
        end
    end
    node.handle_key = function(_, e)
        local state = ui.state(node)
        if state.edit == nil then
            state.edit, state.cursor = node.text, #node.text
            host.text_input(true)
        end
        local text, cursor = state.edit, state.cursor
        if e.kind == "text" then
            edited(node, string.sub(text, 1, cursor) .. e.text .. string.sub(text, cursor + 1), cursor + #e.text)
        elseif e.kind ~= "key_down" then
            return true
        elseif e.name == "backspace" and cursor > 0 then
            local from = before(text, cursor)
            edited(node, string.sub(text, 1, from) .. string.sub(text, cursor + 1), from)
        elseif e.name == "delete" and cursor < #text then
            edited(node, string.sub(text, 1, cursor) .. string.sub(text, after(text, cursor) + 1), cursor)
        elseif e.name == "left" then
            state.cursor = before(text, cursor)
        elseif e.name == "right" then
            state.cursor = after(text, cursor)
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

function natural.field(node)
    return node.width or ui.theme.field.width, node.height or ui.theme.control.height
end

function drawers.field(node)
    local theme, state = ui.theme.field, ui.state(node)
    fill(node.x, node.y, node.w, node.h, theme.ground)
    local editing = state.edit ~= nil
    outline(node.x, node.y, node.w, node.h, 1, if editing then ui.theme.accent else control_ground(node))
    local size, pad = text_size(node), ui.theme.control.pad / 2
    local text = if editing then state.edit else node.text
    local room = node.w - 2 * pad
    -- Scrolled along so that the cursor is always in the box.
    local offset = state.offset or 0
    local cursor_x = 0
    if editing then
        cursor_x = ui.measure(string.sub(text, 1, state.cursor), size)
        offset = math.clamp(offset, cursor_x - room + theme.cursor, cursor_x)
        offset = math.max(0, offset)
        state.offset = offset
    end
    host.clip(node.x + pad, node.y, node.x + node.w - pad, node.y + node.h)
    words(text, node.x + pad - offset, node, size, text_color(node))
    host.unclip()
    if editing then
        local ascent, descent = line_of(size)
        local top = node.y + (node.h - ascent - descent) / 2
        fill(math.round(node.x + pad + cursor_x - offset), top, theme.cursor, ascent + descent, ui.theme.text.color)
    end
    show_focus(node)
end

-- ---- Windows ----

local Window = {}
Window.__index = Window

-- What a window holds let go of as it closes (see Input).
local let_go

-- Windows open, in the order they were opened; and the picture's size.
local open = {}
local opened = 0
local picture_width, picture_height = 0, 0

-- Where an anchor puts a window, as fractions of the room around it.
local ANCHORS = {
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

function ui.window(props)
    local win = setmetatable({}, Window)
    for k, v in props do
        win[k] = v
    end
    local anchor = win.anchor or "center"
    if win.x == nil and ANCHORS[anchor] == nil then
        error(`ui.window: "{anchor}" is not an anchor`, 2)
    end
    return win
end

function Window:is_open()
    return self.order ~= nil
end

function Window:open()
    if self:is_open() then
        return
    end
    opened += 1
    self.order = opened
    table.insert(open, self)
    self:refresh()
end

function Window:close()
    local at = table.find(open, self)
    if at == nil then
        return
    end
    let_go(self)
    -- Let go of, it may have closed itself.
    at = table.find(open, self)
    if at then
        table.remove(open, at)
    end
    self.order = nil
end

-- How high the window's title bar is: none without a title.
function Window:title_height()
    return if self.title then ui.theme.window.title.height else 0
end

-- The window's box, worked out again: its size from what it says or from
-- what is in it, and its place from what it says or from its anchor.
function Window:lay_out()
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
    local x, y = self.x, self.y
    if x == nil or y == nil then
        local anchor = ANCHORS[self.anchor or "center"]
        local margin = self.margin or theme.margin
        x = margin + (picture_width - 2 * margin - w) * anchor[1]
        y = margin + (picture_height - 2 * margin - h) * anchor[2]
    end
    self.box_x, self.box_y = math.round(x), math.round(y)
    self.box_w, self.box_h = math.round(w), math.round(h)
    arrange(tree, self.box_x + pad, self.box_y + title + pad, self.box_w - 2 * pad, self.box_h - title - 2 * pad)
end

function Window:refresh()
    if not self:is_open() then
        return
    end
    local tree = if self.view then self.view() else ui.space({})
    carry(self.tree, tree)
    self.tree = tree
    self:lay_out()
end

function Window:move(x, y, width, height)
    self.x, self.y = x, y
    self.width, self.height = width or self.width, height or self.height
    if self:is_open() then
        self:lay_out()
    end
end

function Window:box()
    return self.box_x, self.box_y, self.box_w, self.box_h
end

-- Where the window's close button is: a square at the right of its title.
function Window:close_box()
    local size = self:title_height()
    return self.box_x + self.box_w - size, self.box_y, size, size
end

function Window:draw()
    local theme = ui.theme.window
    fill(self.box_x, self.box_y, self.box_w, self.box_h, self.ground or theme.ground)
    if self.title then
        local title = theme.title
        local height = self:title_height()
        fill(self.box_x, self.box_y, self.box_w, height, title.ground)
        local ascent, descent = line_of(title.size)
        local baseline = self.box_y + (height - ascent - descent) / 2 + ascent
        host.text(self.box_x + (self.pad or theme.pad), baseline, self.title, title.size, ui.theme.text.color)
        if self.on_close then
            local x, y, w, h = self:close_box()
            if self.close_hovered then
                fill(x, y, w, h, ui.theme.control.hovered)
            end
            local mark = "×"
            host.text(x + (w - ui.measure(mark, title.size)) / 2, baseline, mark, title.size, ui.theme.text.color)
        end
    end
    draw(self.tree)
end

-- Windows open, the one drawn first first.
local function bottom_up()
    local order = table.clone(open)
    table.sort(order, function(a, b)
        local la, lb = a.level or ui.theme.window.level, b.level or ui.theme.window.level
        if la ~= lb then
            return la < lb
        end
        return a.order < b.order
    end)
    return order
end

-- ---- Input ----

-- Where the mouse is, if it has been seen; what holds the mouse while a
-- button is held, if anything does (the button, the window it was pressed
-- in, and what in it: a node, a title being dragged or a close button); and
-- the states marked hovered and focused.
local mouse_x, mouse_y = nil, nil
local held = nil
local hovered = {}
local focused = nil

local function inside(x, y, left, top, w, h)
    return x >= left and y >= top and x < left + w and y < top + h
end

local function over(node, x, y)
    return inside(x, y, node.x, node.y, node.w, node.h)
end

-- The topmost window open that takes input and is under a point.
local function window_at(x, y)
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
local function path_at(win, x, y)
    local path = {}
    local node = win.tree
    while node and over(node, x, y) do
        table.insert(path, node)
        local next_node = nil
        if node.children then
            for i = #node.children, 1, -1 do
                if over(node.children[i], x, y) then
                    next_node = node.children[i]
                    break
                end
            end
        end
        node = next_node
    end
    return path
end

local function takes_input(node)
    return (node.on_click ~= nil or node.focusable == true) and not node.disabled
end

local function pressable_in(path)
    for i = #path, 1, -1 do
        if takes_input(path[i]) then
            return path[i]
        end
    end
    return nil
end

-- Marks what is under the mouse hovered, and nothing else.
local function hover()
    for _, state in hovered do
        state.hovered = nil
    end
    hovered = {}
    for _, win in open do
        win.close_hovered = nil
    end
    if mouse_x == nil or held then
        return
    end
    local win = window_at(mouse_x, mouse_y)
    if win then
        if win.title and win.on_close and inside(mouse_x, mouse_y, win:close_box()) then
            win.close_hovered = true
        end
        for _, node in path_at(win, mouse_x, mouse_y) do
            local state = ui.state(node)
            state.hovered = true
            table.insert(hovered, state)
        end
    end
end

-- The topmost modal window open.
local function modal_window()
    local order = bottom_up()
    for i = #order, 1, -1 do
        if order[i].modal then
            return order[i]
        end
    end
    return nil
end

-- The widgets of a tree that take input, in order.
local function inputs(node, list)
    list = list or {}
    if takes_input(node) then
        table.insert(list, node)
    end
    if node.children then
        for _, child in node.children do
            inputs(child, list)
        end
    end
    return list
end

-- The node with the focus, in any window open.
local function focused_node()
    if focused == nil then
        return nil
    end
    for _, win in open do
        for _, node in inputs(win.tree) do
            if node.state == focused then
                return node
            end
        end
    end
    return nil
end

-- Scrolls the lists a node is in until it shows.
local function reveal(node)
    local child, list = node, node.parent
    while list do
        if list.kind == "list" then
            local state = ui.state(list)
            if child.y < list.y then
                state.scroll = scrolled(list) - (list.y - child.y)
            elseif child.y + child.h > list.y + list.h then
                state.scroll = scrolled(list) + (child.y + child.h - list.y - list.h)
            end
            arrange(list, list.x, list.y, list.w, list.h)
        end
        child, list = list, list.parent
    end
end

focus_on = function(node)
    local was = focused_node()
    if was == node and node ~= nil then
        return
    end
    if focused then
        focused.focused = nil
    end
    focused = if node then ui.state(node) else nil
    if was and was.blur then
        was.blur(was)
    end
    if node then
        focused.focused = true
        reveal(node)
        if node.typing then
            node.handle_key(node, { kind = "focus" })
        end
    end
end

-- The focus moved through a window's widgets in order, `step` on.
local function focus_along(win, step)
    local list = inputs(win.tree)
    if #list == 0 then
        return
    end
    for i, node in list do
        if node.state == focused and focused ~= nil then
            focus_on(list[(i - 1 + step) % #list + 1])
            return
        end
    end
    focus_on(list[if step > 0 then 1 else #list])
end

-- The focus moved on from a node through the widgets of its window, or
-- taken away if it is in none.
focus_next = function(node, step)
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
local function focus_toward(win, dx, dy)
    local list = inputs(win.tree)
    local from = nil
    for _, node in list do
        if node.state == focused and focused ~= nil then
            from = node
        end
    end
    if from == nil then
        focus_on(list[1])
        return
    end
    local fx, fy = from.x + from.w / 2, from.y + from.h / 2
    local best, best_score = nil, math.huge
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

local function click(node)
    if node and node.on_click and not node.disabled then
        node.on_click(node)
    end
end

local function focused_in(win)
    for _, node in inputs(win.tree) do
        if node.state == focused and focused ~= nil then
            return node
        end
    end
    return nil
end

-- A window closing lets go of the mouse, if it holds it, as if its button
-- were let go away from what it pressed; and of the focus, as if a click
-- were made elsewhere, which keeps what a field has had typed in it.
let_go = function(win)
    if held and held.win == win then
        local node = held.node
        held = nil
        if node then
            ui.state(node).pressed = nil
            if node.release then
                node.release(node)
            end
        end
    end
    if focused_in(win) then
        focus_on(nil)
    end
end

local KEY_MOVES = { up = { 0, -1 }, down = { 0, 1 }, left = { -1, 0 }, right = { 1, 0 } }
local PAD_MOVES = { dpad_up = { 0, -1 }, dpad_down = { 0, 1 }, dpad_left = { -1, 0 }, dpad_right = { 1, 0 } }
local KEY_CLICKS = { ["return"] = true, space = true, keypad_enter = true }

-- What a key or a gamepad's button does in the modal window.
local function command(win, e)
    local node = focused_in(win)
    if node and node.handle_key and node.handle_key(node, e) then
        return
    end
    if e.kind == "key_down" then
        local move = KEY_MOVES[e.name]
        if e.name == "tab" then
            focus_along(win, if e.shift then -1 else 1)
        elseif move then
            focus_toward(win, move[1], move[2])
        elseif KEY_CLICKS[e.name] and not e["repeat"] then
            click(node)
        elseif e.name == "escape" and win.on_back then
            win.on_back(win)
        end
    elseif e.kind == "pad_down" then
        local move = PAD_MOVES[e.name]
        if move then
            focus_toward(win, move[1], move[2])
        elseif e.name == "south" then
            click(node)
        elseif e.name == "east" and win.on_back then
            win.on_back(win)
        end
    end
end

-- The left button pressed in a window: on its title, to drag it or close
-- it; or on what is in it.
local function press_in(win, e)
    if win.title and e.y < win.box_y + win:title_height() then
        if win.on_close and inside(e.x, e.y, win:close_box()) then
            held = { button = e.name, win = win, close = win }
        else
            held = { button = e.name, win = win, drag = win, dx = e.x - win.box_x, dy = e.y - win.box_y }
        end
        return
    end
    local target = pressable_in(path_at(win, e.x, e.y))
    held = { button = e.name, win = win, node = target }
    if target then
        ui.state(target).pressed = true
        if target.press then
            target.press(target, e.x, e.y)
        end
    end
end

-- The mouse moved while a button holds it.
local function held_move(e)
    if held.drag then
        local win = held.drag
        local x = math.clamp(e.x - held.dx, 40 - win.box_w, picture_width - 40)
        local y = math.clamp(e.y - held.dy, 0, math.max(0, picture_height - win:title_height()))
        win:move(x, y)
    elseif held.node then
        ui.state(held.node).pressed = over(held.node, e.x, e.y) or nil
        if held.node.drag then
            held.node.drag(held.node, e.x, e.y)
        end
    end
end

-- The button holding the mouse let go.
local function held_up(e)
    local was = held
    held = nil
    if was.close then
        if inside(e.x, e.y, was.close:close_box()) then
            was.close.on_close(was.close)
        end
    elseif was.node then
        local target = was.node
        ui.state(target).pressed = nil
        if target.release then
            target.release(target)
        end
        if over(target, e.x, e.y) then
            click(target)
        end
    end
end

-- The wheel over a window: the deepest list under the mouse scrolled.
local function wheel(win, e)
    local path = path_at(win, mouse_x, mouse_y)
    for i = #path, 1, -1 do
        local list = path[i]
        if list.kind == "list" then
            ui.state(list).scroll = scrolled(list) - e.y * ui.theme.list.step
            arrange(list, list.x, list.y, list.w, list.h)
            return
        end
    end
end

local function mouse_event(e)
    local kind = e.kind
    mouse_x, mouse_y = e.x, e.y
    if kind == "mouse_move" then
        if held then
            held_move(e)
            return true
        end
        hover()
        return false
    elseif kind == "mouse_down" then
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
            held = { button = e.name, win = win }
        end
        hover()
        return true
    end
    -- Let go.
    if held == nil then
        return false
    end
    if held.button == e.name then
        held_up(e)
        hover()
    end
    return true
end

-- Gives the toolkit an event from the player's devices: true if the
-- interface takes it.
function ui.event(e)
    local kind = e.kind
    if kind == "mouse_move" or kind == "mouse_down" or kind == "mouse_up" then
        return mouse_event(e)
    elseif kind == "wheel" then
        local win = if mouse_x ~= nil then window_at(mouse_x, mouse_y) else nil
        if win then
            wheel(win, e)
        end
        return win ~= nil
    end
    local typing = focused_node()
    if typing and typing.typing then
        if kind == "key_down" or kind == "key_up" or kind == "text" then
            if kind ~= "key_up" then
                typing.handle_key(typing, e)
            end
            return true
        end
    end
    if kind == "text" then
        return false
    end
    local win = modal_window()
    if win == nil then
        return false
    end
    if kind == "key_down" or kind == "pad_down" then
        focus_shown = true
    end
    command(win, e)
    return true
end

-- Draws every window open over a picture `width` by `height` points, laying
-- each out again if the picture's size has changed.
function ui.frame(width, height)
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
