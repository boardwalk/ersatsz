-- The interface's toolkit: `local ui = require("ui")`.
--
-- A script describes what a window shows as a tree of widgets, from a function
-- of its own state (the view). The toolkit lays the tree out, keeps it, and
-- draws it every frame until the script asks for it again:
--
--   local count = 0
--   local win = ui.window{ anchor = "top_left", view = function()
--       return ui.column{ gap = 4,
--           ui.text{ "Counted" },
--           ui.text{ tostring(count), size = 20 },
--       }
--   end }
--   win:open()
--   ...
--   count += 1
--   win:refresh()
--
-- and from the entry's frame function, once a frame, ui.frame(width, height)
-- draws every window open.
--
-- After a change, win:refresh() runs the view again and lays the tree out
-- again. A node that kept its place in the tree (the same kind, at the same
-- key) keeps its `state`, a table the toolkit gives each node for what it
-- remembers between refreshes: ui.state(node). The children of a row, a
-- column or a stack that all have a `key`, no two the same, are matched by
-- key and not by place: give list rows and anything that comes and goes a key.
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
--                                               or "right"
--   ui.space{ width = 0, height = 0 }           room, or with `fill`, all that
--                                               is left
--
-- Any widget may also have `on_click = function(node) end`, which makes it
-- one that can be clicked, and focused (see Input).
--
-- `pad` is room left inside a row's, a column's or a stack's edges. A colour
-- is {r, g, b, a}, each from 0 to 1, as it is picked (the host's, see
-- src/interface/host.h); a is 1 if it is left out. Sizes are pixels; text
-- sizes are pixels to the em. Children later in a tree are drawn over those
-- before.
--
-- Windows:
--
--   local win = ui.window{ view = function() return widget end, ... }
--     x, y           where its top left is, in pixels from the picture's;
--                    or, without them,
--     anchor         where on the picture it is put: "top_left", "top",
--                    "top_right", "left", "center", "right", "bottom_left",
--                    "bottom" or "bottom_right"; "center" without one
--     margin         how far an anchored window is kept from the picture's
--                    edges
--     width, height  its size; without them, the size of what is in it
--     ground, pad    its colour, under what is in it, and room inside its
--                    edges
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
--     that can be clicked presses it, and letting go over it clicks it.
--     Otherwise the mouse goes on to the game.
--   - The keyboard and the gamepad go to the topmost modal window, if one is
--     open, and on to the game if none is. There Tab and Shift+Tab move the
--     focus through the widgets that can be clicked in order, the arrow keys
--     and the D-pad move it to the nearest that way, Return, Space and the
--     south button click the one focused, and Escape and the east button
--     call the window's on_back.
--
-- A widget knows how it stands in its state (ui.state): `hovered` while the
-- mouse is over it or over what is in it, `pressed` while it is held down
-- with the mouse over it, and `focused` while it has the focus. The toolkit
-- marks them; a widget looks at them as it is drawn.
--
-- ui.theme holds what widgets and windows take when they are not told.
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
    gap = 4,
    window = { ground = { 0.07, 0.08, 0.1, 0.85 }, pad = 8, margin = 8, level = 10 },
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

function ui.row(props)
    return widget("row", props or {}, children_of)
end

function ui.column(props)
    return widget("column", props or {}, children_of)
end

function ui.stack(props)
    return widget("stack", props or {}, children_of)
end

function ui.text(props)
    if type(props) == "string" then
        props = { props }
    end
    return widget("text", props, function(node, p)
        node.text = tostring(node.text or p[1] or "")
    end)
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

function natural.text(node)
    local size = node.size or ui.theme.text.size
    local ascent, descent = line_of(size)
    node.words_width = ui.measure(node.text, size)
    return node.width or math.ceil(node.words_width), node.height or math.ceil(ascent + descent)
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
        local gap = node.gap or ui.theme.gap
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
    node.nw, node.nh = node.width or (w + 2 * pad), node.height or (h + 2 * pad)
    return node.nw, node.nh
end

-- Gives a node its box, its edges on whole pixels.
local function place(node, x, y, w, h)
    local left, top = math.round(x), math.round(y)
    node.x, node.y = left, top
    node.w, node.h = math.round(x + w) - left, math.round(y + h) - top
end

local function arrange(node, x, y, w, h)
    place(node, x, y, w, h)
    if not node.children then
        return
    end
    local pad = node.pad or 0
    x, y, w, h = node.x + pad, node.y + pad, math.max(0, node.w - 2 * pad), math.max(0, node.h - 2 * pad)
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

local function draw(node)
    if node.ground then
        host.fill(node.x, node.y, node.x + node.w, node.y + node.h, node.ground)
    end
    if node.kind == "text" then
        local size = node.size or ui.theme.text.size
        local ascent, descent = line_of(size)
        local x = node.x
        if node.align == "center" then
            x += (node.w - node.words_width) / 2
        elseif node.align == "right" then
            x += node.w - node.words_width
        end
        local baseline = node.y + (node.h - ascent - descent) / 2 + ascent
        host.text(x, baseline, node.text, size, node.color or ui.theme.text.color)
    elseif node.children then
        for _, child in node.children do
            draw(child)
        end
    end
end

-- ---- Windows ----

local Window = {}
Window.__index = Window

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
    if at then
        table.remove(open, at)
    end
    self.order = nil
end

-- The window's box, worked out again: its size from what it says or from
-- what is in it, and its place from what it says or from its anchor.
function Window:lay_out()
    local tree = self.tree
    local theme = ui.theme.window
    local pad = self.pad or theme.pad
    local nw, nh = measure(tree)
    local w = self.width or (nw + 2 * pad)
    local h = self.height or (nh + 2 * pad)
    local x, y = self.x, self.y
    if x == nil or y == nil then
        local anchor = ANCHORS[self.anchor or "center"]
        local margin = self.margin or theme.margin
        x = margin + (picture_width - 2 * margin - w) * anchor[1]
        y = margin + (picture_height - 2 * margin - h) * anchor[2]
    end
    self.box_x, self.box_y = math.round(x), math.round(y)
    self.box_w, self.box_h = math.round(w), math.round(h)
    arrange(tree, self.box_x + pad, self.box_y + pad, self.box_w - 2 * pad, self.box_h - 2 * pad)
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
-- button is held, if anything does; and the states marked hovered and
-- focused.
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

local function clickable_in(path)
    for i = #path, 1, -1 do
        if path[i].on_click then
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
    if mouse_x == nil or held then
        return
    end
    local win = window_at(mouse_x, mouse_y)
    if win then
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

-- The widgets of a tree that can be clicked, in order.
local function clickables(node, list)
    list = list or {}
    if node.on_click then
        table.insert(list, node)
    end
    if node.children then
        for _, child in node.children do
            clickables(child, list)
        end
    end
    return list
end

local function focus_on(node)
    if focused then
        focused.focused = nil
    end
    focused = if node then ui.state(node) else nil
    if focused then
        focused.focused = true
    end
end

-- The focus moved through a window's widgets in order, `step` on.
local function focus_along(win, step)
    local list = clickables(win.tree)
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

-- The focus moved to the nearest widget that way (dx, dy) from the one
-- focused: the nearest by how far it is that way and twice how far it is
-- aside.
local function focus_toward(win, dx, dy)
    local list = clickables(win.tree)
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
    if node and node.on_click then
        node.on_click(node)
    end
end

local function focused_in(win)
    for _, node in clickables(win.tree) do
        if node.state == focused and focused ~= nil then
            return node
        end
    end
    return nil
end

local KEY_MOVES = { up = { 0, -1 }, down = { 0, 1 }, left = { -1, 0 }, right = { 1, 0 } }
local PAD_MOVES = { dpad_up = { 0, -1 }, dpad_down = { 0, 1 }, dpad_left = { -1, 0 }, dpad_right = { 1, 0 } }
local KEY_CLICKS = { ["return"] = true, space = true, keypad_enter = true }

-- What a key or a gamepad's button does in the modal window.
local function command(win, e)
    if e.kind == "key_down" then
        local move = KEY_MOVES[e.name]
        if e.name == "tab" then
            focus_along(win, if e.shift then -1 else 1)
        elseif move then
            focus_toward(win, move[1], move[2])
        elseif KEY_CLICKS[e.name] and not e["repeat"] then
            click(focused_in(win))
        elseif e.name == "escape" and win.on_back then
            win.on_back(win)
        end
    elseif e.kind == "pad_down" then
        local move = PAD_MOVES[e.name]
        if move then
            focus_toward(win, move[1], move[2])
        elseif e.name == "south" then
            click(focused_in(win))
        elseif e.name == "east" and win.on_back then
            win.on_back(win)
        end
    end
end

-- Gives the toolkit an event from the player's devices: true if the
-- interface takes it.
function ui.event(e)
    local kind = e.kind
    if kind == "mouse_move" then
        mouse_x, mouse_y = e.x, e.y
        if held then
            if held.node then
                ui.state(held.node).pressed = over(held.node, e.x, e.y) or nil
            end
            return true
        end
        hover()
        return false
    elseif kind == "mouse_down" then
        mouse_x, mouse_y = e.x, e.y
        if held then
            return true
        end
        local win = window_at(e.x, e.y)
        if win == nil then
            return false
        end
        local target = if e.name == "left" then clickable_in(path_at(win, e.x, e.y)) else nil
        held = { button = e.name, node = target }
        hover()
        if target then
            ui.state(target).pressed = true
        end
        return true
    elseif kind == "mouse_up" then
        mouse_x, mouse_y = e.x, e.y
        if held == nil then
            return false
        end
        if held.button == e.name then
            local target = held.node
            held = nil
            if target then
                ui.state(target).pressed = nil
                if over(target, e.x, e.y) then
                    click(target)
                end
            end
            hover()
        end
        return true
    elseif kind == "wheel" then
        return mouse_x ~= nil and window_at(mouse_x, mouse_y) ~= nil
    end
    local win = modal_window()
    if win == nil then
        return false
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
        local ground = win.ground or ui.theme.window.ground
        host.fill(win.box_x, win.box_y, win.box_x + win.box_w, win.box_y + win.box_h, ground)
        draw(win.tree)
    end
end

return ui
