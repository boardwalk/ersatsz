-- The interface's toolkit: windows and widgets. docs/toolkit.md explains how
-- to use it, and lists the widgets and what they take.

local host = require("@host")

export type Color = host.Color
export type Key = string | number

export type State = {
    hovered: boolean?,
    pressed: boolean?,
    focused: boolean?,
    bar: boolean?,
    value: number?,
    -- True if the left half of a menu was pressed.
    back: boolean?,
    -- A field's text while it is typed in.
    edit: string?,
    cursor: number?,
    offset: number?,
    scroll: number?,
}

-- A widget: the props it was given, and what the toolkit adds.
export type Node = {
    kind: string,
    state: State,
    x: number,
    y: number,
    w: number,
    h: number,
    -- The size it would like.
    nw: number,
    nh: number,
    parent: Node?,
    children: { Node }?,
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
    -- For widgets that take input: see docs/toolkit.md.
    focusable: boolean?,
    typing: boolean?,
    press: ((Node, number, number) -> ())?,
    drag: ((Node, number, number) -> ())?,
    release: ((Node) -> ())?,
    focus: ((Node) -> ())?,
    handle_key: ((Node, host.Event) -> boolean)?,
    blur: ((Node) -> ())?,
    words_width: number?,
    -- The height of all of a list's rows.
    content: number?,
}

-- Props are written out in full, since Luau checks a table against an
-- intersection of types less well.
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
    secret: boolean?,
}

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
    -- Goes up with each window opened. Nil while it is closed.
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
    get_box: (self: Window) -> (number, number, number, number),
    update_layout: (self: Window) -> (),
    get_title_height: (self: Window) -> number,
    get_close_box: (self: Window) -> (number, number, number, number),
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
    -- The scroll bar is drawn `bar` wide, and takes the mouse `grab` wide.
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

-- Returns how far a line reaches above its baseline and below it.
local function get_line_metrics(size: number): (number, number)
    local line = lines[size]
    if not line then
        local ascent, descent = host.get_metrics(size)
        line = { ascent = ascent, descent = descent }
        lines[size] = line
    end
    return line.ascent, line.descent
end

-- ---- Widgets ----

-- Keeps the named props, not the children or words.
local function make_node(kind: string, props: any): Node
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

-- Leaves out children that are false.
local function make_group(kind: string, props: any): Node
    local node = make_node(kind, props)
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

-- The words may come first in the props, or as `text`.
local function make_text_node(kind: string, props: any): Node
    if type(props) == "string" then
        props = { props }
    end
    local node = make_node(kind, props)
    node.text = tostring(if props then props.text or props[1] or "" else "")
    return node
end

function ui.row(props: GroupProps?): Node
    return make_group("row", props)
end

function ui.column(props: GroupProps?): Node
    return make_group("column", props)
end

function ui.stack(props: GroupProps?): Node
    return make_group("stack", props)
end

function ui.list(props: ListProps?): Node
    return make_group("list", props)
end

function ui.text(props: TextProps | string): Node
    return make_text_node("text", props)
end

function ui.space(props: Common?): Node
    return make_node("space", props)
end

function ui.get_state(node: Node): State
    return node.state
end

-- ---- Layout ----

-- Sizes are measured from the leaves up, then boxes are handed out from the
-- root down.
local measurers: { [string]: (Node) -> (number, number) } = {}

local function get_line_height(size: number): number
    local ascent, descent = get_line_metrics(size)
    return math.ceil(ascent + descent)
end

measurers.text = function(node: Node): (number, number)
    local size = node.size or ui.theme.text.size
    local words_width = ui.measure(node.text, size)
    node.words_width = words_width
    return node.width or math.ceil(words_width), node.height or get_line_height(size)
end

measurers.space = function(node: Node): (number, number)
    return node.width or 0, node.height or 0
end

local function measure_node(node: Node): (number, number)
    local of = measurers[node.kind]
    if of then
        node.nw, node.nh = of(node)
        return node.nw, node.nh
    end
    local children = node.children or {}
    local pad = node.pad or 0
    local w, h = 0, 0
    if node.kind == "stack" then
        for _, child in children do
            local cw, ch = measure_node(child)
            w = math.max(w, (child.left or 0) + cw)
            h = math.max(h, (child.top or 0) + ch)
        end
    else
        local along_x = node.kind == "row"
        local gap = node.gap or (if node.kind == "list" then 0 else ui.theme.gap)
        for i, child in children do
            local cw, ch = measure_node(child)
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
        node.content = h
        local most = node.max_height
        local high = node.height or (if most then math.min(h, most) else ui.theme.list.height)
        node.nw, node.nh = node.width or (w + ui.theme.list.grab), high
        return node.nw, node.nh
    end
    node.nw, node.nh = node.width or (w + 2 * pad), node.height or (h + 2 * pad)
    return node.nw, node.nh
end

-- Puts the edges on whole points.
local function set_box(node: Node, x: number, y: number, w: number, h: number)
    local left, top = math.round(x), math.round(y)
    node.x, node.y = left, top
    node.w, node.h = math.round(x + w) - left, math.round(y + h) - top
end

-- Keeps a list's scroll within its rows, and returns it.
local function clamp_scroll(list: Node): number
    local most = math.max(0, (list.content or 0) - list.h)
    local scroll = math.clamp(list.state.scroll or 0, 0, most)
    list.state.scroll = scroll
    return scroll
end

-- Returns the top and length of a scroll bar's thumb.
local function get_thumb(list: Node): (number, number)
    local content = list.content or 0
    local length = math.min(list.h, math.max(ui.theme.list.bar * 4, list.h * list.h / content))
    return list.y + (list.h - length) * clamp_scroll(list) / (content - list.h), length
end

local function arrange_node(node: Node, left_at: number, top_at: number, width: number, height: number)
    set_box(node, left_at, top_at, width, height)
    local children = node.children
    if not children then
        return
    end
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
                arrange_node(child, x + left, y + top, w - left, h - top)
            else
                arrange_node(child, x + left, y + top, child.nw, child.nh)
            end
        end
        return
    end
    if node.kind == "list" then
        local at = y - clamp_scroll(node)
        local gap = node.gap or 0
        local across = w - ui.theme.list.grab
        for _, child in children do
            arrange_node(child, x, at, across, child.nh)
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
            -- Centred on the row's height unless it fills it.
            local ch = if child.fill_across then h else math.min(child.nh, h)
            arrange_node(child, x + at, y + (h - ch) / 2, size, ch)
        else
            local cw = if child.fill_across ~= false then w else math.min(child.nw, w)
            arrange_node(child, x, y + at, cw, size)
        end
        at += size + gap
    end
end

function ui.arrange(tree: Node, x: number, y: number, width: number?, height: number?): Node
    measure_node(tree)
    arrange_node(tree, x, y, width or tree.nw, height or tree.nh)
    return tree
end

-- ---- Keeping state across refreshes ----

local function has_unique_keys(children: { Node }): boolean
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

-- Gives new nodes the state of the old ones in the same place.
local function copy_state(old: Node?, new: Node)
    if old == nil or old.kind ~= new.kind or old.key ~= new.key then
        return
    end
    new.state = old.state
    local before, after = old.children, new.children
    if not (before and after) then
        return
    end
    if has_unique_keys(before) and has_unique_keys(after) then
        local was: { [Key]: Node } = {}
        for _, child in before do
            was[child.key :: Key] = child
        end
        for _, child in after do
            copy_state(was[child.key :: Key], child)
        end
    else
        for i, child in after do
            copy_state(before[i], child)
        end
    end
end

-- ---- Drawing ----

local drawers: { [string]: (Node) -> () } = {}
-- True if a key or the gamepad moved the focus last.
local focus_shown = false

local function fill(x: number, y: number, w: number, h: number, color: Color)
    host.fill(x, y, x + w, y + h, color)
end

-- Just inside the box.
local function draw_border(x: number, y: number, w: number, h: number, thick: number, color: Color)
    fill(x, y, w, thick, color)
    fill(x, y + h - thick, w, thick, color)
    fill(x, y + thick, thick, h - 2 * thick, color)
    fill(x + w - thick, y + thick, thick, h - 2 * thick, color)
end

-- Centred on the node's height.
local function draw_words(text: string, x: number, node: Node, size: number, color: Color, effects: host.Effects?)
    local ascent, descent = get_line_metrics(size)
    local baseline = node.y + (node.h - ascent - descent) / 2 + ascent
    host.draw_text(x, baseline, text, size, color, effects)
end

local function get_effects(node: Node): host.Effects?
    if node.outline or node.shadow or node.glow then
        return { outline = node.outline, shadow = node.shadow, glow = node.glow }
    end
    return nil
end

local function get_control_color(node: Node): Color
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
        draw_border(node.x - 2, node.y - 2, node.w + 4, node.h + 4, 2, ui.theme.focus)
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
    draw_words(node.text, x, node, size, node.color or ui.theme.text.color, get_effects(node))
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
        local top, length = get_thumb(node)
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

local function get_text_size(node: Node): number
    return node.size or ui.theme.text.size
end

local function get_text_color(node: Node): Color
    return if node.disabled then ui.theme.dim else node.color or ui.theme.text.color
end

local LEFT: { [string]: boolean } = { left = true, dpad_left = true }
local RIGHT: { [string]: boolean } = { right = true, dpad_right = true }

-- Returns -1 for left, 1 for right and 0 for anything else.
local function get_direction(e: host.Event): number
    local name = if e.kind == "key_down" then e.name elseif e.kind == "pad_down" then e.name else nil
    return if name == nil then 0 elseif LEFT[name] then -1 elseif RIGHT[name] then 1 else 0
end

function ui.button(props: ButtonProps | string): Node
    local node = make_text_node("button", props)
    node.focusable = true
    return node
end

measurers.button = function(node: Node): (number, number)
    local theme = ui.theme.control
    local width = ui.measure(node.text, get_text_size(node)) + 2 * theme.pad
    return node.width or math.max(theme.least, math.ceil(width)), node.height or theme.height
end

drawers.button = function(node: Node)
    fill(node.x, node.y, node.w, node.h, get_control_color(node))
    local size = get_text_size(node)
    draw_words(node.text, node.x + (node.w - ui.measure(node.text, size)) / 2, node, size, get_text_color(node))
    show_focus(node)
end

function ui.checkbox(props: CheckboxProps): Node
    local node = make_text_node("checkbox", props)
    local on_change, checked = props.on_change, props.checked
    node.on_click = function()
        if on_change then
            on_change(not checked)
        end
    end
    return node
end

measurers.checkbox = function(node: Node): (number, number)
    local theme = ui.theme.checkbox
    local width = theme.box + theme.gap + ui.measure(node.text, get_text_size(node))
    return node.width or math.ceil(width), node.height or math.max(theme.box, get_line_height(get_text_size(node)))
end

drawers.checkbox = function(node: Node)
    local box = ui.theme.checkbox.box
    local top = node.y + math.round((node.h - box) / 2)
    fill(node.x, top, box, box, get_control_color(node))
    if node.checked then
        fill(node.x + 4, top + 4, box - 8, box - 8, if node.disabled then ui.theme.dim else ui.theme.accent)
    end
    draw_words(node.text, node.x + box + ui.theme.checkbox.gap, node, get_text_size(node), get_text_color(node))
    if focus_shown and node.state.focused then
        draw_border(node.x - 2, top - 2, box + 4, box + 4, 2, ui.theme.focus)
    end
end

local function get_slider_value(node: Node, x: number): number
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
    local node = make_node("slider", props)
    local on_change = if props then props.on_change else nil
    local on_release = if props then props.on_release else nil
    local function set_value(value: number)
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
        set_value(get_slider_value(node, x))
    end
    node.drag = function(_: Node, x: number)
        set_value(get_slider_value(node, x))
    end
    node.release = function()
        release()
    end
    node.handle_key = function(_: Node, e: host.Event): boolean
        local way = get_direction(e)
        if way == 0 or node.disabled then
            return false
        end
        local least, most = node.min or 0, node.max or 1
        local given = node.step or 0
        local step = if given > 0 then given else (most - least) / 20
        set_value(math.clamp((node.value or least) + way * step, math.min(least, most), math.max(least, most)))
        release()
        return true
    end
    return node
end

measurers.slider = function(node: Node): (number, number)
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
    fill(thumb_x, thumb_top, theme.thumb, theme.thumb, get_control_color(node))
    draw_border(thumb_x, thumb_top, theme.thumb, theme.thumb, 1, mark)
    show_focus(node)
end

function ui.menu(props: MenuProps?): Node
    local node = make_node("menu", props)
    local on_change = if props then props.on_change else nil
    local function step_choice(way: number)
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
        step_choice(if back then -1 else 1)
    end
    node.press = function(_: Node, x: number)
        node.state.back = x < node.x + node.w / 2
    end
    node.handle_key = function(_: Node, e: host.Event): boolean
        local way = get_direction(e)
        if way == 0 then
            return false
        end
        step_choice(way)
        return true
    end
    return node
end

measurers.menu = function(node: Node): (number, number)
    local theme = ui.theme.menu
    local widest = 0
    for _, choice in node.choices or {} do
        widest = math.max(widest, ui.measure(choice, get_text_size(node)))
    end
    return node.width or math.max(theme.least, math.ceil(widest) + 2 * theme.arrow), node.height or ui.theme.control.height
end

drawers.menu = function(node: Node)
    local theme = ui.theme.menu
    fill(node.x, node.y, node.w, node.h, get_control_color(node))
    local size, color = get_text_size(node), get_text_color(node)
    local choice = (node.choices or {})[node.selected or 1] or ""
    draw_words("‹", node.x + (theme.arrow - ui.measure("‹", size)) / 2, node, size, color)
    draw_words("›", node.x + node.w - (theme.arrow + ui.measure("›", size)) / 2, node, size, color)
    draw_words(choice, node.x + (node.w - ui.measure(choice, size)) / 2, node, size, color)
    show_focus(node)
end

-- Tells whether a position is inside a UTF-8 character. Positions are byte
-- counts from the start of the text.
local function is_continuation(text: string, at: number): boolean
    local byte = string.byte(text, at + 1)
    return byte ~= nil and byte >= 0x80 and byte < 0xC0
end

local function find_previous(text: string, at: number): number
    if at <= 0 then
        return 0
    end
    at -= 1
    while at > 0 and is_continuation(text, at) do
        at -= 1
    end
    return at
end

local function find_next(text: string, at: number): number
    if at >= #text then
        return #text
    end
    at += 1
    while at < #text and is_continuation(text, at) do
        at += 1
    end
    return at
end

local set_focus: (Node?) -> ()
local focus_next: (Node, number) -> ()
local focus_first: (Window, (string | number)?) -> ()

function ui.field(props: FieldProps?): Node
    local node = make_node("field", props)
    node.text = if props then props.text or "" else ""
    node.secret = if props then props.secret else nil
    local on_commit = if props then props.on_commit else nil
    local on_edit = if props then props.on_edit else nil
    -- Runs while the field is typed in.
    local function set_text(text: string, cursor: number)
        node.state.edit, node.state.cursor = text, cursor
        if on_edit then
            on_edit(text)
        end
    end
    node.focusable = true
    node.typing = true
    node.press = function()
        set_focus(node)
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
            -- The field keeps the text even if its maker does nothing with it.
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
            set_text(string.sub(text, 1, cursor) .. e.text .. string.sub(text, cursor + 1), cursor + #e.text)
        elseif e.kind ~= "key_down" then
            return true
        elseif e.name == "backspace" and cursor > 0 then
            local from = find_previous(text, cursor)
            set_text(string.sub(text, 1, from) .. string.sub(text, cursor + 1), from)
        elseif e.name == "delete" and cursor < #text then
            set_text(string.sub(text, 1, cursor) .. string.sub(text, find_next(text, cursor) + 1), cursor)
        elseif e.name == "left" then
            state.cursor = find_previous(text, cursor)
        elseif e.name == "right" then
            state.cursor = find_next(text, cursor)
        elseif e.name == "home" then
            state.cursor = 0
        elseif e.name == "end" then
            state.cursor = #text
        elseif e.name == "tab" then
            focus_next(node, if e.shift then -1 else 1)
        elseif e.name == "return" or e.name == "keypad_enter" then
            set_focus(nil)
        end
        return true
    end
    return node
end

measurers.field = function(node: Node): (number, number)
    return node.width or ui.theme.field.width, node.height or ui.theme.control.height
end

drawers.field = function(node: Node)
    local theme, state = ui.theme.field, node.state
    fill(node.x, node.y, node.w, node.h, theme.ground)
    local edit = state.edit
    draw_border(node.x, node.y, node.w, node.h, 1, if edit ~= nil then ui.theme.accent else get_control_color(node))
    local size, pad = get_text_size(node), ui.theme.control.pad / 2
    local text = edit or node.text
    local before = if edit ~= nil then string.sub(edit, 1, state.cursor or #edit) else ""
    if node.secret then
        -- One star for each character.
        text = string.rep("*", utf8.len(text) or #text)
        before = string.rep("*", utf8.len(before) or #before)
    end
    local room = node.w - 2 * pad
    local offset = state.offset or 0
    local cursor_x = 0
    if edit ~= nil then
        cursor_x = ui.measure(before, size)
        -- Scrolled so that the cursor is in the box.
        offset = math.max(0, math.clamp(offset, cursor_x - room + theme.cursor, cursor_x))
        state.offset = offset
    end
    host.clip(node.x + pad, node.y, node.x + node.w - pad, node.y + node.h)
    draw_words(text, node.x + pad - offset, node, size, get_text_color(node))
    host.unclip()
    if edit ~= nil then
        local ascent, descent = get_line_metrics(size)
        local top = node.y + (node.h - ascent - descent) / 2
        fill(math.round(node.x + pad + cursor_x - offset), top, theme.cursor, ascent + descent, ui.theme.text.color)
    end
    show_focus(node)
end

-- ---- Windows ----

local release_input: (Window) -> ()

-- In the order they were opened.
local open: { Window } = {}
local opened = 0
local picture_width, picture_height = 0, 0

-- As shares of the room around the window.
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

local function get_title_height(self: Window): number
    return if self.title then ui.theme.window.title.height else 0
end

local function update_layout(self: Window)
    local tree = self.tree
    local theme = ui.theme.window
    local pad = self.pad or theme.pad
    local title = self:get_title_height()
    local nw, nh = measure_node(tree)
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
    arrange_node(tree, self.box_x + pad, self.box_y + title + pad, self.box_w - 2 * pad, self.box_h - title - 2 * pad)
end

local function refresh(self: Window)
    if not self:is_open() then
        return
    end
    local tree = if self.view then self.view() else ui.space({})
    copy_state(self.tree, tree)
    self.tree = tree
    self:update_layout()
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
    release_input(self)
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
        self:update_layout()
    end
end

local function get_box(self: Window): (number, number, number, number)
    return self.box_x, self.box_y, self.box_w, self.box_h
end

-- A square at the right of the title bar.
local function get_close_box(self: Window): (number, number, number, number)
    local size = self:get_title_height()
    return self.box_x + self.box_w - size, self.box_y, size, size
end

local function draw_window(self: Window)
    local theme = ui.theme.window
    fill(self.box_x, self.box_y, self.box_w, self.box_h, self.ground or theme.ground)
    local title = self.title
    if title then
        local bar = theme.title
        local height = self:get_title_height()
        fill(self.box_x, self.box_y, self.box_w, height, bar.ground)
        local ascent, descent = get_line_metrics(bar.size)
        local baseline = self.box_y + (height - ascent - descent) / 2 + ascent
        host.draw_text(self.box_x + (self.pad or theme.pad), baseline, title, bar.size, ui.theme.text.color)
        if self.on_close then
            local x, y, w, h = self:get_close_box()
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
        tree = make_node("space", nil),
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
        get_box = get_box,
        update_layout = update_layout,
        get_title_height = get_title_height,
        get_close_box = get_close_box,
        draw = draw_window,
        focus_first = function(self: Window, key: (string | number)?)
            focus_first(self, key)
        end,
    }
end

-- The window on top comes last.
local function get_draw_order(): { Window }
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

-- The target of a held mouse button: `dx` and `dy` are from a dragged window's
-- corner, or from the top of a scroll bar's thumb.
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

local mouse_x: number?, mouse_y: number? = nil, nil
local held: Held? = nil
-- States marked as hovered, to clear them again.
local hovered: { State } = {}
local focused: State? = nil

local function is_inside(x: number, y: number, left: number, top: number, w: number, h: number): boolean
    return x >= left and y >= top and x < left + w and y < top + h
end

local function is_over(node: Node, x: number, y: number): boolean
    return is_inside(x, y, node.x, node.y, node.w, node.h)
end

local function find_window(x: number, y: number): Window?
    local order = get_draw_order()
    for i = #order, 1, -1 do
        local win = order[i]
        if win.input ~= false and is_inside(x, y, win.box_x, win.box_y, win.box_w, win.box_h) then
            return win
        end
    end
    return nil
end

-- Finds the nodes under a point, from the root to the deepest.
local function find_path(win: Window, x: number, y: number): { Node }
    local path: { Node } = {}
    local node: Node? = win.tree
    while node and is_over(node, x, y) do
        table.insert(path, node)
        local next_node: Node? = nil
        local children = node.children
        if children then
            for i = #children, 1, -1 do
                if is_over(children[i], x, y) then
                    next_node = children[i]
                    break
                end
            end
        end
        node = next_node
    end
    return path
end

local function can_take_input(node: Node): boolean
    return (node.on_click ~= nil or node.focusable == true) and not node.disabled
end

local function find_pressable(path: { Node }): Node?
    for i = #path, 1, -1 do
        if can_take_input(path[i]) then
            return path[i]
        end
    end
    return nil
end

-- Finds the outermost list whose scroll bar is under the point, since outer
-- bars are drawn on top.
local function find_bar(path: { Node }, x: number): Node?
    for _, node in path do
        if node.kind == "list" and (node.content or 0) > node.h and x >= node.x + node.w - ui.theme.list.grab then
            return node
        end
    end
    return nil
end

local function update_hover()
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
    local win = find_window(x, y)
    if win then
        if win.title and win.on_close and is_inside(x, y, win:get_close_box()) then
            win.close_hovered = true
        end
        local path = find_path(win, x, y)
        for _, node in path do
            node.state.hovered = true
            table.insert(hovered, node.state)
        end
        local list = find_bar(path, x)
        if list then
            list.state.bar = true
        end
    end
end

local function find_modal(): Window?
    local order = get_draw_order()
    for i = #order, 1, -1 do
        if order[i].modal then
            return order[i]
        end
    end
    return nil
end

local function collect_inputs(node: Node, list: { Node }?): { Node }
    local found = list or {}
    if can_take_input(node) then
        table.insert(found, node)
    end
    for _, child in node.children or {} do
        collect_inputs(child, found)
    end
    return found
end

-- Finds the node with the focus in one window, and then in any.
local function find_focus_in(win: Window): Node?
    if focused == nil then
        return nil
    end
    for _, node in collect_inputs(win.tree) do
        if node.state == focused then
            return node
        end
    end
    return nil
end

local function find_focus(): Node?
    for _, win in open do
        local node = find_focus_in(win)
        if node then
            return node
        end
    end
    return nil
end

-- Scrolls every list around a node until it shows.
local function scroll_to(node: Node)
    local child, list = node, node.parent
    while list do
        if list.kind == "list" then
            if child.y < list.y then
                list.state.scroll = clamp_scroll(list) - (list.y - child.y)
            elseif child.y + child.h > list.y + list.h then
                list.state.scroll = clamp_scroll(list) + (child.y + child.h - list.y - list.h)
            end
            arrange_node(list, list.x, list.y, list.w, list.h)
        end
        child, list = list, list.parent
    end
end

set_focus = function(node: Node?)
    local was = find_focus()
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
        scroll_to(node)
        if node.focus then
            node.focus(node)
        end
    end
end

-- Goes round from the last widget to the first.
local function move_focus(win: Window, step: number)
    local list = collect_inputs(win.tree)
    if #list == 0 then
        return
    end
    for i, node in list do
        if focused ~= nil and node.state == focused then
            set_focus(list[(i - 1 + step) % #list + 1])
            return
        end
    end
    set_focus(list[if step > 0 then 1 else #list])
end

focus_first = function(win: Window, key: (string | number)?)
    focus_shown = true
    local list = collect_inputs(win.tree)
    for _, node in list do
        if key ~= nil and node.key == key then
            set_focus(node)
            return
        end
    end
    set_focus(list[1])
end

focus_next = function(node: Node, step: number)
    for _, win in open do
        if table.find(collect_inputs(win.tree), node) then
            move_focus(win, step)
            return
        end
    end
    set_focus(nil)
end

-- Picks the nearest by distance ahead plus twice the distance aside.
local function move_focus_toward(win: Window, dx: number, dy: number)
    local list = collect_inputs(win.tree)
    local from = find_focus_in(win)
    if from == nil then
        set_focus(list[1])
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
        set_focus(best)
    end
end

local function call_on_click(node: Node?)
    if node and node.on_click and not node.disabled then
        node.on_click(node)
    end
end

-- A slider held in the window is released, and a field typed in commits its
-- text.
release_input = function(win: Window)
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
    if find_focus_in(win) then
        set_focus(nil)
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

local function handle_command(win: Window, e: host.Event)
    local node = find_focus_in(win)
    if node and node.handle_key and node.handle_key(node, e) then
        return
    end
    if e.kind == "key_down" then
        local way = KEY_MOVES[e.name]
        if e.name == "tab" then
            move_focus(win, if e.shift then -1 else 1)
        elseif way then
            move_focus_toward(win, way[1], way[2])
        elseif KEY_CLICKS[e.name] and not e.repeated then
            call_on_click(node)
        end
    elseif e.kind == "pad_down" then
        local way = PAD_MOVES[e.name]
        if way then
            move_focus_toward(win, way[1], way[2])
        elseif e.name == "south" then
            call_on_click(node)
        end
    end
end

-- Lays the whole window out: after a refresh a held list is an old node, which
-- only shares its state with the new one.
local function scroll_to_thumb(win: Window, list: Node, top: number)
    local _, length = get_thumb(list)
    local along = (top - list.y) / math.max(1, list.h - length)
    list.state.scroll = math.round(along * ((list.content or 0) - list.h))
    win:update_layout()
end

local function handle_press(win: Window, e: host.MouseDown)
    if win.title and e.y < win.box_y + win:get_title_height() then
        local closing = win.on_close ~= nil and is_inside(e.x, e.y, win:get_close_box())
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
    local path = find_path(win, e.x, e.y)
    local list = find_bar(path, e.x)
    if list then
        local top, length = get_thumb(list)
        local dy = if e.y >= top and e.y < top + length then e.y - top else length / 2
        held = { button = e.name, win = win, node = list, bar = true, dx = 0, dy = dy }
        list.state.pressed = true
        scroll_to_thumb(win, list, e.y - dy)
        return
    end
    local target = find_pressable(path)
    held = { button = e.name, win = win, node = target, dx = 0, dy = 0 }
    if target then
        target.state.pressed = true
        if target.press then
            target.press(target, e.x, e.y)
        end
    end
end

local function handle_drag(holding: Held, e: host.MouseMove)
    local node = holding.node
    if holding.drag then
        local win = holding.win
        local x = math.clamp(e.x - holding.dx, 40 - win.box_w, picture_width - 40)
        local y = math.clamp(e.y - holding.dy, 0, math.max(0, picture_height - win:get_title_height()))
        win:move(x, y)
    elseif node and holding.bar then
        scroll_to_thumb(holding.win, node, e.y - holding.dy)
    elseif node then
        node.state.pressed = is_over(node, e.x, e.y) or nil
        if node.drag then
            node.drag(node, e.x, e.y)
        end
    end
end

local function handle_release(holding: Held, e: host.MouseUp)
    held = nil
    local win, node = holding.win, holding.node
    if holding.close then
        if win.on_close and is_inside(e.x, e.y, win:get_close_box()) then
            win.on_close(win)
        end
    elseif node then
        node.state.pressed = nil
        if node.release then
            node.release(node)
        end
        if is_over(node, e.x, e.y) and not holding.bar then
            call_on_click(node)
        end
    end
end

local function handle_wheel(win: Window, x: number, y: number, e: host.Wheel)
    local path = find_path(win, x, y)
    for i = #path, 1, -1 do
        local list = path[i]
        if list.kind == "list" then
            list.state.scroll = clamp_scroll(list) - e.y * ui.theme.list.step
            arrange_node(list, list.x, list.y, list.w, list.h)
            return
        end
    end
end

local function handle_mouse_move(e: host.MouseMove): boolean
    mouse_x, mouse_y = e.x, e.y
    if held then
        handle_drag(held, e)
        return true
    end
    update_hover()
    return false
end

local function handle_mouse_down(e: host.MouseDown): boolean
    mouse_x, mouse_y = e.x, e.y
    if held then
        return true
    end
    local win = find_window(e.x, e.y)
    local typing = find_focus()
    if typing and typing.typing and not (win and e.name == "left" and is_over(typing, e.x, e.y)) then
        set_focus(nil)
    end
    if win == nil then
        return false
    end
    focus_shown = false
    if e.name == "left" then
        handle_press(win, e)
    else
        held = { button = e.name, win = win, dx = 0, dy = 0 }
    end
    update_hover()
    return true
end

local function handle_mouse_up(e: host.MouseUp): boolean
    mouse_x, mouse_y = e.x, e.y
    if held == nil then
        return false
    end
    if held.button == e.name then
        handle_release(held, e)
        update_hover()
    end
    return true
end

-- Leaves the text field in use as it was before, or else calls `on_back` of the
-- modal window. Returns false if there is neither.
local function go_back(): boolean
    local field = find_focus()
    if field and field.typing then
        field.state.edit = nil
        set_focus(nil)
        return true
    end
    local win = find_modal()
    if win and win.on_back then
        win.on_back(win)
    end
    return win ~= nil
end

function ui.handle_event(e: host.Event): boolean
    if e.kind == "action" then
        return e.name == "back" and go_back()
    elseif e.kind == "mouse_move" then
        return handle_mouse_move(e)
    elseif e.kind == "mouse_down" then
        return handle_mouse_down(e)
    elseif e.kind == "mouse_up" then
        return handle_mouse_up(e)
    elseif e.kind == "wheel" then
        local x, y = mouse_x, mouse_y
        local win = if x ~= nil and y ~= nil then find_window(x, y) else nil
        if win and x ~= nil and y ~= nil then
            handle_wheel(win, x, y, e)
        end
        return win ~= nil
    end
    local typing = find_focus()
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
    local win = find_modal()
    if win == nil then
        return false
    end
    if e.kind == "key_down" or e.kind == "pad_down" then
        focus_shown = true
    end
    handle_command(win, e)
    return true
end

-- Compares tables by what they hold.
function ui.is_equal(a: any, b: any): boolean
    if a == b then
        return true
    elseif type(a) ~= "table" or type(b) ~= "table" then
        return false
    end
    for key, value in a do
        if not ui.is_equal(value, b[key]) then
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

function ui.draw(width: number, height: number)
    if width ~= picture_width or height ~= picture_height then
        picture_width, picture_height = width, height
        for _, win in open do
            win:update_layout()
        end
    end
    update_hover()
    for _, win in get_draw_order() do
        win:draw()
    end
end

return ui
