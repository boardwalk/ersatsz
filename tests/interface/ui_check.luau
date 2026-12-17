-- Checks the toolkit's layout and refresh (assets/interface/ui.luau).
-- ersatsz-interfacecheck runs it as an entry, beside the game's own
-- scripts. Its frame fails, saying which checks did, if any does; and draws
-- two windows over each other, whose order the program checks.

local host = require("host")
local ui = require("ui")

local failed = {}

local function expect(ok, what)
    if not ok then
        table.insert(failed, what)
    end
end

local function box(node)
    return `{node.x},{node.y} {node.w}x{node.h}`
end

local function check_rows_and_columns()
    local a, b = ui.space({ width = 10, height = 5 }), ui.space({ width = 20, height = 9 })
    local row = ui.lay_out(ui.row({ gap = 4, a, b }), 0, 0)
    expect(box(row) == "0,0 34x9", "a row is as wide as its children and gaps, as high as the highest")
    expect(box(a) == "0,2 10x5" and box(b) == "14,0 20x9", "a row puts its children side by side, centred")

    local top, middle, bottom = ui.space({ height = 10 }), ui.space({ fill = true }), ui.space({ height = 10 })
    local column = ui.lay_out(ui.column({ gap = 0, top, middle, bottom }), 0, 0, 50, 100)
    expect(
        box(top) == "0,0 50x10" and box(middle) == "0,10 50x80" and box(bottom) == "0,90 50x10",
        "down a column, a child that fills takes the room left, and every child the column's width"
    )

    local narrow = ui.space({ width = 7, height = 3, fill_across = false })
    ui.lay_out(ui.column({ narrow }), 0, 0, 50, 20)
    expect(box(narrow) == "0,0 7x3", "a child that does not fill across keeps its own width")

    local tall = ui.space({ width = 5, height = 2, fill_across = true })
    ui.lay_out(ui.row({ tall, ui.space({ width = 5, height = 12 }) }), 0, 0)
    expect(box(tall) == "0,0 5x12", "across a row, a child that fills across takes its height")

    local inside = ui.space({ width = 10, height = 10 })
    local padded = ui.lay_out(ui.column({ pad = 5, ground = { 0, 0, 0 }, inside }), 3, 4)
    expect(box(padded) == "3,4 20x20" and box(inside) == "8,9 10x10", "pad is room inside the edges")

    local shares = { ui.space({ fill = true }), ui.space({ fill = true }), ui.space({ fill = true }) }
    ui.lay_out(ui.row({ gap = 0, shares[1], shares[2], shares[3] }), 0.25, 0, 10, 4)
    local edges_meet = shares[1].x + shares[1].w == shares[2].x and shares[2].x + shares[2].w == shares[3].x
    expect(
        edges_meet and shares[1].x == 0 and shares[3].x + shares[3].w == 10,
        "what is shared out is on whole pixels, edge to edge"
    )
end

local function check_stacks_and_text()
    local corner = ui.space({ left = 4, top = 6, width = 3, height = 2 })
    local over = ui.space({ left = 2, top = 1, fill = true })
    local stack = ui.lay_out(ui.stack({ corner, over }), 10, 10, 40, 30)
    expect(box(corner) == "14,16 3x2", "a stack puts a child at its left and top")
    expect(box(over) == "12,11 38x29", "a child that fills a stack takes the rest of it")
    expect(stack.nw == 7 and stack.nh == 8, "a stack is as big as its children reach")

    local words = ui.text({ "Sphinx of quartz", size = 16 })
    ui.lay_out(words, 0, 0)
    local ascent, descent = host.metrics(16)
    expect(
        words.w == math.ceil(host.measure("Sphinx of quartz", 16)) and words.h == math.ceil(ascent + descent),
        "text is as wide as its words and as high as its line"
    )
end

local function check_refresh()
    local order = { "a", "b", "c" }
    local win = ui.window({
        x = 0,
        y = 0,
        view = function()
            local column = {}
            for _, key in order do
                table.insert(column, ui.text({ key, key = key }))
            end
            return ui.column(column)
        end,
    })
    win:open()
    for _, child in win.tree.children do
        ui.state(child).was = child.text
    end
    order = { "c", "a" }
    win:refresh()
    local kept = true
    for _, child in win.tree.children do
        kept = kept and child.state ~= nil and child.state.was == child.text
    end
    expect(kept and #win.tree.children == 2, "children with keys keep their state by key")

    order = { "c", "a" }
    local plain = ui.window({
        x = 0,
        y = 0,
        view = function()
            if order[1] == "x" then
                return ui.row({ ui.text({ "x" }) })
            end
            return ui.column({ ui.text({ order[1] }), ui.text({ order[2] }) })
        end,
    })
    plain:open()
    ui.state(plain.tree.children[2]).mark = true
    order = { "d", "e" }
    plain:refresh()
    expect(plain.tree.children[2].state and plain.tree.children[2].state.mark, "children without keys keep it by place")
    order = { "x" }
    plain:refresh()
    expect(plain.tree.state == nil and plain.tree.children[1].state == nil, "what changes kind starts afresh")
    win:close()
    plain:close()
end

local function check_windows()
    local fixed = ui.window({ anchor = "bottom_right", margin = 8, pad = 2, view = function()
        return ui.space({ width = 20, height = 10 })
    end })
    fixed:open()
    ui.frame(640, 360)
    local x, y, w, h = fixed:box()
    expect(w == 24 and h == 14 and x == 640 - 8 - 24 and y == 360 - 8 - 14, "a window is as big as what is in it, at its anchor")
    ui.frame(800, 400)
    x, y = fixed:box()
    expect(x == 800 - 8 - 24 and y == 400 - 8 - 14, "a window is put back at its anchor when the picture changes size")
    fixed:move(10, 20, 100, nil)
    x, y, w, h = fixed:box()
    expect(x == 10 and y == 20 and w == 100 and h == 14, "a window moved is where it was put, at its size")
    fixed:close()
    expect(not fixed:is_open(), "a window closed is not open")
end

local function check_input()
    local clicks = {}
    local function clicker(name)
        return ui.space({
            width = 20,
            height = 10,
            key = name,
            on_click = function()
                table.insert(clicks, name)
            end,
        })
    end
    local menu = ui.window({
        x = 100,
        y = 100,
        pad = 0,
        modal = true,
        view = function()
            return ui.column({ gap = 0, ui.row({ gap = 0, clicker("a"), clicker("b") }), clicker("c") })
        end,
        on_back = function(win)
            win.backed = true
        end,
    })
    menu:open()
    local function node(name)
        local row, c = menu.tree.children[1], menu.tree.children[2]
        return ({ a = row.children[1], b = row.children[2], c = c })[name]
    end
    local function state(name)
        return ui.state(node(name))
    end

    expect(not ui.event({ kind = "mouse_down", name = "left", x = 10, y = 10 }), "a button where there is no window goes to the game")
    expect(not ui.event({ kind = "mouse_up", name = "left", x = 10, y = 10 }), "and so does letting it go")
    expect(not ui.event({ kind = "mouse_move", x = 105, y = 105 }), "the mouse moved over a window goes to the game too")
    expect(state("a").hovered and menu.tree.state.hovered and not state("b").hovered, "what is under the mouse is hovered")
    expect(ui.event({ kind = "mouse_down", name = "left", x = 105, y = 105 }), "a button over a window is taken")
    expect(state("a").pressed, "a widget that can be clicked is pressed")
    expect(ui.event({ kind = "mouse_up", name = "left", x = 106, y = 104 }), "letting it go is taken")
    expect(#clicks == 1 and clicks[1] == "a" and not state("a").pressed, "letting go over it clicks it")

    ui.event({ kind = "mouse_down", name = "left", x = 105, y = 105 })
    expect(ui.event({ kind = "mouse_move", x = 300, y = 300 }), "the mouse is held while a button is")
    expect(not state("a").pressed, "a widget is not pressed while the mouse is off it")
    ui.event({ kind = "mouse_up", name = "left", x = 300, y = 300 })
    expect(#clicks == 1, "letting go off it does not click it")
    expect(not ui.event({ kind = "mouse_move", x = 300, y = 300 }), "the mouse is let go with the button")

    expect(ui.event({ kind = "mouse_down", name = "right", x = 125, y = 105 }), "the right button over a window is taken")
    expect(not state("b").pressed, "and presses nothing")
    ui.event({ kind = "mouse_up", name = "right", x = 125, y = 105 })
    expect(ui.event({ kind = "wheel", x = 0, y = 1 }), "the wheel over a window is taken")

    ui.event({ kind = "key_down", name = "tab" })
    expect(state("a").focused, "Tab focuses the first widget that can be clicked")
    ui.event({ kind = "key_down", name = "tab" })
    ui.event({ kind = "key_down", name = "tab", shift = true })
    ui.event({ kind = "key_down", name = "tab", shift = true })
    expect(state("c").focused and not state("a").focused, "Shift+Tab goes back, round from the first to the last")
    ui.event({ kind = "pad_down", name = "dpad_up" })
    expect(state("a").focused, "the D-pad moves the focus to the nearest that way")
    ui.event({ kind = "key_down", name = "right" })
    expect(state("b").focused, "and so do the arrow keys")
    ui.event({ kind = "key_down", name = "return" })
    ui.event({ kind = "pad_down", name = "south" })
    expect(#clicks == 3 and clicks[2] == "b" and clicks[3] == "b", "Return and the south button click what is focused")
    menu:refresh()
    ui.event({ kind = "key_down", name = "space" })
    expect(#clicks == 4 and clicks[4] == "b", "the focus stays where it was across a refresh")
    expect(ui.event({ kind = "key_down", name = "escape" }) and menu.backed, "Escape calls on_back")
    expect(ui.event({ kind = "pad_axis", name = "left_x", value = 0.5 }), "a modal window takes the gamepad")
    menu:close()
    expect(not ui.event({ kind = "key_down", name = "w" }), "with no modal window open, keys go to the game")

    local readout = ui.window({ x = 0, y = 0, input = false, view = function()
        return ui.space({ width = 50, height = 50 })
    end })
    readout:open()
    expect(not ui.event({ kind = "mouse_down", name = "left", x = 10, y = 10 }), "a window that takes no input lets the mouse through")
    ui.event({ kind = "mouse_up", name = "left", x = 10, y = 10 })
    readout:close()
end

check_rows_and_columns()
check_stacks_and_text()
check_refresh()
check_windows()
check_input()

-- Two windows, the one opened first over the other.
local over = ui.window({ x = 0, y = 0, level = 20, ground = { 1, 0, 0 } })
local under = ui.window({ x = 0, y = 0, ground = { 0, 1, 0 } })
over:open()
under:open()

return {
    frame = function(_facts, width, height)
        if #failed > 0 then
            error(`{#failed} failed:\n` .. table.concat(failed, "\n"))
        end
        ui.frame(width, height)
    end,
}
