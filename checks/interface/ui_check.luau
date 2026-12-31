-- Checks the interface toolkit (assets/interface/ui.luau). Run by
-- ersatsz-interfacecheck beside the game's own scripts. Its frame raises an
-- error that lists the failed checks, or draws two windows that overlap, so
-- that the program can check their order.

local host = require("@host")
local keyboard = require("@game/interface/keyboard")
local ui = require("@game/interface/ui")

local failed = {}

local function expect(ok, what)
    if not ok then
        table.insert(failed, what)
    end
end

local function write_box(node)
    return `{node.x},{node.y} {node.w}x{node.h}`
end

local function check_rows_and_columns()
    local a, b = ui.space({ width = 10, height = 5 }), ui.space({ width = 20, height = 9 })
    local row = ui.arrange(ui.row({ gap = 4, a, b }), 0, 0)
    expect(write_box(row) == "0,0 34x9", "a row is as wide as its children and gaps, and as high as its highest child")
    expect(write_box(a) == "0,2 10x5" and write_box(b) == "14,0 20x9", "a row places its children side by side, centred")

    local top, middle, bottom = ui.space({ height = 10 }), ui.space({ fill = true }), ui.space({ height = 10 })
    local column = ui.arrange(ui.column({ gap = 0, top, middle, bottom }), 0, 0, 50, 100)
    expect(
        write_box(top) == "0,0 50x10" and write_box(middle) == "0,10 50x80" and write_box(bottom) == "0,90 50x10",
        "a child that fills a column takes the free height, and every child gets the column's width"
    )

    local narrow = ui.space({ width = 7, height = 3, fill_across = false })
    ui.arrange(ui.column({ narrow }), 0, 0, 50, 20)
    expect(write_box(narrow) == "0,0 7x3", "a child without fill_across keeps its own width")

    local tall = ui.space({ width = 5, height = 2, fill_across = true })
    ui.arrange(ui.row({ tall, ui.space({ width = 5, height = 12 }) }), 0, 0)
    expect(write_box(tall) == "0,0 5x12", "a child with fill_across takes the row's height")

    local inside = ui.space({ width = 10, height = 10 })
    local padded = ui.arrange(ui.column({ pad = 5, ground = { 0, 0, 0 }, inside }), 3, 4)
    expect(write_box(padded) == "3,4 20x20" and write_box(inside) == "8,9 10x10", "pad leaves space inside the edges")

    local shares = { ui.space({ fill = true }), ui.space({ fill = true }), ui.space({ fill = true }) }
    ui.arrange(ui.row({ gap = 0, shares[1], shares[2], shares[3] }), 0.25, 0, 10, 4)
    local edges_meet = shares[1].x + shares[1].w == shares[2].x and shares[2].x + shares[2].w == shares[3].x
    expect(
        edges_meet and shares[1].x == 0 and shares[3].x + shares[3].w == 10,
        "shared space is divided into whole pixels without gaps"
    )
end

local function check_stacks_and_text()
    local corner = ui.space({ left = 4, top = 6, width = 3, height = 2 })
    local over = ui.space({ left = 2, top = 1, fill = true })
    local stack = ui.arrange(ui.stack({ corner, over }), 10, 10, 40, 30)
    expect(write_box(corner) == "14,16 3x2", "a stack places a child at its left and top")
    expect(write_box(over) == "12,11 38x29", "a child that fills a stack takes the rest of it")
    expect(stack.nw == 7 and stack.nh == 8, "a stack is as large as its children need")

    local words = ui.text({ "Sphinx of quartz", size = 16 })
    ui.arrange(words, 0, 0)
    local ascent, descent = host.get_metrics(16)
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
        ui.get_state(child).was = child.text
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
    ui.get_state(plain.tree.children[2]).mark = true
    order = { "d", "e" }
    plain:refresh()
    expect(plain.tree.children[2].state and plain.tree.children[2].state.mark, "children without keys keep their state by position")
    order = { "x" }
    plain:refresh()
    expect(plain.tree.state.mark == nil and plain.tree.children[1].state.mark == nil, "a child that changes kind gets new state")
    win:close()
    plain:close()
end

local function check_windows()
    local fixed = ui.window({ anchor = "bottom_right", margin = 8, pad = 2, view = function()
        return ui.space({ width = 20, height = 10 })
    end })
    fixed:open()
    ui.draw(640, 360)
    local x, y, w, h = fixed:get_box()
    expect(w == 24 and h == 14 and x == 640 - 8 - 24 and y == 360 - 8 - 14, "a window is as large as its contents, at its anchor")
    ui.draw(800, 400)
    x, y = fixed:get_box()
    expect(x == 800 - 8 - 24 and y == 400 - 8 - 14, "a window goes back to its anchor when the screen changes size")
    fixed:move(10, 20, 100, nil)
    x, y, w, h = fixed:get_box()
    expect(x == 10 and y == 20 and w == 100 and h == 14, "a window that was moved stays there")
    fixed:close()
    expect(not fixed:is_open(), "a closed window is not open")
end

local function check_input()
    local clicks = {}
    local function make_clicker(name)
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
            return ui.column({ gap = 0, ui.row({ gap = 0, make_clicker("a"), make_clicker("b") }), make_clicker("c") })
        end,
        on_back = function(win)
            win.backed = true
        end,
    })
    menu:open()
    local function get_node(name)
        local row, c = menu.tree.children[1], menu.tree.children[2]
        return ({ a = row.children[1], b = row.children[2], c = c })[name]
    end
    local function get_state(name)
        return ui.get_state(get_node(name))
    end

    expect(not ui.handle_event({ kind = "mouse_down", name = "left", x = 10, y = 10 }), "a mouse button outside every window goes to the game")
    expect(not ui.handle_event({ kind = "mouse_up", name = "left", x = 10, y = 10 }), "releasing it goes to the game too")
    expect(not ui.handle_event({ kind = "mouse_move", x = 105, y = 105 }), "mouse movement over a window also goes to the game")
    expect(get_state("a").hovered and menu.tree.state.hovered and not get_state("b").hovered, "the widget under the mouse is hovered")
    expect(ui.handle_event({ kind = "mouse_down", name = "left", x = 105, y = 105 }), "a mouse button over a window is taken")
    expect(get_state("a").pressed, "a clickable widget is pressed")
    expect(ui.handle_event({ kind = "mouse_up", name = "left", x = 106, y = 104 }), "releasing the button is taken")
    expect(#clicks == 1 and clicks[1] == "a" and not get_state("a").pressed, "releasing the button over the widget clicks it")

    ui.handle_event({ kind = "mouse_down", name = "left", x = 105, y = 105 })
    expect(ui.handle_event({ kind = "mouse_move", x = 300, y = 300 }), "the window keeps the mouse while a button is held")
    expect(not get_state("a").pressed, "a widget is not pressed while the mouse is off it")
    ui.handle_event({ kind = "mouse_up", name = "left", x = 300, y = 300 })
    expect(#clicks == 1, "releasing the button off the widget does not click it")
    expect(not ui.handle_event({ kind = "mouse_move", x = 300, y = 300 }), "releasing the button gives the mouse back to the game")

    expect(ui.handle_event({ kind = "mouse_down", name = "right", x = 125, y = 105 }), "the right button over a window is taken")
    expect(not get_state("b").pressed, "the right button does not press a widget")
    ui.handle_event({ kind = "mouse_up", name = "right", x = 125, y = 105 })
    expect(ui.handle_event({ kind = "wheel", x = 0, y = 1 }), "the wheel over a window is taken")

    ui.handle_event({ kind = "key_down", name = "tab" })
    expect(get_state("a").focused, "Tab focuses the first clickable widget")
    ui.handle_event({ kind = "key_down", name = "tab" })
    ui.handle_event({ kind = "key_down", name = "tab", shift = true })
    ui.handle_event({ kind = "key_down", name = "tab", shift = true })
    expect(get_state("c").focused and not get_state("a").focused, "Shift+Tab goes back, and from the first to the last")
    ui.handle_event({ kind = "pad_down", name = "dpad_up" })
    expect(get_state("a").focused, "the D-pad moves the focus to the nearest widget in that direction")
    ui.handle_event({ kind = "key_down", name = "right" })
    expect(get_state("b").focused, "the arrow keys move the focus too")
    expect(ui.handle_event({ kind = "action", name = "select" }), "a modal window takes the button that selects")
    expect(#clicks == 2 and clicks[2] == "b", "selecting clicks the focused widget")
    menu:refresh()
    ui.handle_event({ kind = "action", name = "select" })
    expect(#clicks == 3 and clicks[3] == "b", "the focus stays after a refresh")
    expect(ui.handle_event({ kind = "action", name = "go_back" }) and menu.backed, "going back calls on_back")
    expect(ui.handle_event({ kind = "pad_axis", name = "left_x", value = 0.5 }), "a modal window takes gamepad input")
    menu:close()
    expect(not ui.handle_event({ kind = "key_down", name = "w" }), "keys go to the game when no modal window is open")
    expect(not ui.handle_event({ kind = "action", name = "go_back" }), "going back does nothing when no modal window is open")
    expect(not ui.handle_event({ kind = "action", name = "select" }), "selecting does nothing when no modal window is open")

    local readout = ui.window({ x = 0, y = 0, input = false, view = function()
        return ui.space({ width = 50, height = 50 })
    end })
    readout:open()
    expect(not ui.handle_event({ kind = "mouse_down", name = "left", x = 10, y = 10 }), "a window without input lets the mouse through")
    ui.handle_event({ kind = "mouse_up", name = "left", x = 10, y = 10 })
    readout:close()
end

local function check_widgets()
    local said = {}
    local volume, lit, quality, name = 0.5, false, 1, "ab"
    local win
    win = ui.window({
        x = 0,
        y = 0,
        pad = 0,
        modal = true,
        title = "Check",
        on_close = function(w)
            said.closed = w
        end,
        view = function()
            local rows = {}
            for i = 1, 10 do
                table.insert(rows, ui.button({ `row {i}`, key = i, height = 20 }))
            end
            rows.height = 60
            return ui.column({
                gap = 0,
                ui.slider({ value = volume, min = 0, max = 10, step = 1, width = 112, fill_across = false, on_change = function(v)
                    volume = v
                    win:refresh()
                end, on_release = function(v)
                    said.released = v
                end }),
                ui.checkbox({ "Lit", checked = lit, on_change = function(on)
                    lit = on
                    win:refresh()
                end }),
                ui.menu({ choices = { "a", "b", "c" }, selected = quality, width = 120, on_change = function(i)
                    quality = i
                    win:refresh()
                end }),
                ui.field({ text = name, on_commit = function(text)
                    name = text
                    win:refresh()
                end, on_edit = function(text)
                    said.edited = text
                end }),
                ui.button({ "Off", disabled = true, on_click = function()
                    said.disabled_clicked = true
                end }),
                ui.list(rows),
            })
        end,
    })
    win:open()
    local function get_child(i)
        return win.tree.children[i]
    end
    local function send_click(x, y)
        ui.handle_event({ kind = "mouse_down", name = "left", x = x, y = y })
        ui.handle_event({ kind = "mouse_up", name = "left", x = x, y = y })
    end
    local slider = get_child(1)
    -- The thumb is 12 wide, and moves 100 points for 0 to 10.
    ui.handle_event({ kind = "mouse_down", name = "left", x = slider.x + 6 + 30, y = slider.y + 5 })
    expect(volume == 3, "pressing a slider moves it there, in steps")
    ui.handle_event({ kind = "mouse_move", x = slider.x + 6 + 71, y = slider.y + 200 })
    expect(volume == 7 and said.released == nil, "dragging a slider moves it")
    ui.handle_event({ kind = "mouse_up", name = "left", x = slider.x + 6 + 71, y = slider.y + 200 })
    expect(said.released == 7, "releasing a slider reports its value")
    ui.handle_event({ kind = "key_down", name = "tab" })
    ui.handle_event({ kind = "key_down", name = "right" })
    expect(volume == 8, "the arrow keys move a focused slider one step")

    local box = get_child(2)
    send_click(box.x + 2, box.y + 2)
    expect(lit, "clicking a checkbox ticks it")
    send_click(get_child(2).x + 2, get_child(2).y + 2)
    expect(not lit, "clicking it again clears it")

    local menu = get_child(3)
    send_click(menu.x + menu.w - 2, menu.y + 2)
    expect(quality == 2, "clicking the right half of a menu selects the next choice")
    send_click(get_child(3).x + 2, get_child(3).y + 2)
    send_click(get_child(3).x + 2, get_child(3).y + 2)
    expect(quality == 3, "clicking the left half selects the one before, and goes from the first to the last")

    local field = get_child(4)
    send_click(field.x + 2, field.y + 2)
    expect(ui.handle_event({ kind = "text", text = "c" }), "a focused field takes text")
    expect(ui.handle_event({ kind = "key_down", name = "w" }), "a focused field takes keys")
    ui.handle_event({ kind = "text", text = "é" })
    ui.handle_event({ kind = "key_down", name = "left" })
    ui.handle_event({ kind = "key_down", name = "backspace" })
    expect(said.edited == "abé", "text can be typed, moved through and deleted")
    expect(not ui.handle_event({ kind = "action", name = "select" }), "a focused field does not take the button that selects")
    ui.handle_event({ kind = "key_down", name = "return" })
    expect(name == "abé", "Return commits the text")
    send_click(get_child(4).x + 2, get_child(4).y + 2)
    ui.handle_event({ kind = "text", text = "zz" })
    ui.handle_event({ kind = "action", name = "go_back" })
    expect(name == "abé" and get_child(4).state.edit ~= "abézz", "going back restores the text")
    send_click(get_child(4).x + 2, get_child(4).y + 2)
    ui.handle_event({ kind = "text", text = "!" })
    send_click(get_child(1).x + 2, get_child(1).y + 2)
    expect(name == "abé!", "clicking elsewhere commits the text")
    expect(not ui.handle_event({ kind = "text", text = "x" }), "text is not taken when no field is focused")

    local number = ui.window({ x = 0, y = 300, title = "Number", view = function()
        return ui.field({ text = "11.55", select_all = true, on_commit = function(text)
            said.number = text
        end })
    end })
    number:open()
    send_click(number.tree.x + 2, number.tree.y + 2)
    ui.handle_event({ kind = "key_down", name = "3" })
    ui.handle_event({ kind = "text", text = "3" })
    ui.handle_event({ kind = "text", text = ".8" })
    ui.handle_event({ kind = "key_down", name = "return" })
    expect(said.number == "3.8", "typing replaces the text of a field that selects all of it")

    local entered = 0
    local form = ui.window({ x = 0, y = 400, title = "Form", view = function()
        return ui.column({
            ui.field({ key = "first" }),
            ui.field({ key = "second", on_enter = function()
                entered += 1
            end }),
        })
    end })
    form:open()
    form:focus_first("first")
    ui.handle_event({ kind = "key_down", name = "return" })
    expect(entered == 0 and ui.get_typed() == form.tree.children[2], "Return goes on to the next field")
    ui.handle_event({ kind = "key_down", name = "return", repeated = true })
    expect(entered == 0, "a key that repeats does not count as Return")
    ui.handle_event({ kind = "key_down", name = "return" })
    expect(entered == 1 and ui.get_typed() == nil, "Return in the last field sends the form")
    form:move(5000, 5000)
    local left, top = form:get_box()
    expect(left < 5000 and top < 5000, "a window stays in reach")
    form:close()
    number:close()

    local off = get_child(5)
    send_click(off.x + 2, off.y + 2)
    expect(not said.disabled_clicked, "a disabled button cannot be clicked")

    local list = get_child(6)
    expect(list.h == 60 and list.content == 200, "a list has the height it is given, and its rows keep their own")
    local short = ui.arrange(ui.list({ max_height = 50, ui.space({ height = 30 }) }), 0, 0)
    local tall = ui.arrange(ui.list({ max_height = 50, ui.space({ height = 80 }) }), 0, 0)
    expect(short.h == 30 and tall.h == 50, "a list is as high as its rows, up to max_height")
    ui.handle_event({ kind = "mouse_move", x = list.x + 5, y = list.y + 5 })
    ui.handle_event({ kind = "wheel", x = 0, y = -1 })
    expect(list.children[1].y == list.y - 40, "the wheel scrolls a list")
    ui.handle_event({ kind = "wheel", x = 0, y = -10 })
    expect(list.children[10].y + 20 == list.y + list.h, "a list does not scroll past its last row")
    for _ = 1, 5 do
        ui.handle_event({ kind = "key_down", name = "tab" })
    end
    expect(name == "abé!", "going through a field with Tab does not change it")
    expect(list.children[1].state and list.children[1].state.focused, "Tab reaches a list's rows after a field")
    expect(list.children[1].y == list.y, "the list scrolls to the focused row")

    -- The bar's thumb is 18 of 60 points, so it moves 42 for the 140 hidden.
    list = get_child(6)
    local bar_x = list.x + list.w - 2
    ui.handle_event({ kind = "mouse_move", x = bar_x, y = list.y + 5 })
    expect(list.state.bar, "a list notices the mouse over its scroll bar")
    ui.handle_event({ kind = "mouse_hide" })
    expect(not list.state.bar and not list.state.hovered, "nothing is under a hidden cursor")
    ui.handle_event({ kind = "mouse_down", name = "left", x = bar_x, y = list.y + 5 })
    ui.handle_event({ kind = "mouse_move", x = bar_x - 300, y = list.y + 5 + 21 })
    expect(list.children[1].y == list.y - 70, "dragging the scroll bar scrolls the list, even with the mouse beside the bar")
    win:refresh()
    list = get_child(6)
    ui.handle_event({ kind = "mouse_move", x = bar_x, y = list.y + 5 + 42 })
    expect(list.children[1].y == list.y - 140, "dragging goes on after a refresh")
    expect(list.state.bar and list.state.pressed, "the scroll bar stays pressed while it is dragged")
    ui.handle_event({ kind = "mouse_up", name = "left", x = bar_x - 300, y = list.y + 5 })
    expect(not list.state.bar and not list.state.pressed, "releasing the button ends the drag")
    ui.handle_event({ kind = "mouse_down", name = "left", x = bar_x, y = list.y + 30 })
    expect(list.children[1].y == list.y - 70, "pressing the bar beside the thumb centres the thumb there")
    ui.handle_event({ kind = "mouse_move", x = bar_x, y = list.y - 100 })
    ui.handle_event({ kind = "mouse_up", name = "left", x = bar_x, y = list.y - 100 })
    expect(list.children[1].y == list.y, "it can then be dragged, but not past the first row")

    local x, y = win:get_box()
    ui.draw(640, 360)
    ui.handle_event({ kind = "mouse_down", name = "left", x = x + 5, y = y + 5 })
    ui.handle_event({ kind = "mouse_move", x = x + 105, y = y + 55 })
    ui.handle_event({ kind = "mouse_up", name = "left", x = x + 105, y = y + 55 })
    local moved_x, moved_y = win:get_box()
    expect(moved_x == x + 100 and moved_y == y + 50, "dragging a window's title moves the window")
    local cx, cy = win:get_close_box()
    send_click(cx + 2, cy + 2)
    expect(said.closed == win, "the close button calls on_close")

    said.released = nil
    slider = get_child(1)
    ui.handle_event({ kind = "mouse_down", name = "left", x = slider.x + 6 + 50, y = slider.y + 5 })
    win:close()
    expect(said.released == 5, "closing a window releases a slider that is being dragged")
    expect(not ui.handle_event({ kind = "mouse_move", x = 1, y = 1 }), "closing the window gives the mouse back to the game")
    win:open()
    send_click(get_child(4).x + 2, get_child(4).y + 2)
    ui.handle_event({ kind = "text", text = "?" })
    win:close()
    expect(name == "abé!?", "closing a window keeps the text typed in a field")
    expect(not ui.handle_event({ kind = "text", text = "x" }), "closing the window gives the keyboard back to the game")
    -- These fields have no on_commit, and must keep their text all the same.
    local form = ui.window({
        x = 0,
        y = 0,
        input = true,
        view = function()
            return ui.column({ ui.field({ key = "first" }), ui.field({ key = "second" }) })
        end,
    })
    form:open()
    local first, second = form.tree.children[1], form.tree.children[2]
    send_click(first.x + 2, first.y + 2)
    ui.handle_event({ kind = "text", text = "kept" })
    send_click(second.x + 2, second.y + 2)
    ui.handle_event({ kind = "text", text = "too" })
    expect(first.text == "kept" and first.state.edit == nil, "a field keeps its text when the focus leaves it")
    ui.handle_event({ kind = "key_down", name = "tab", repeated = false, shift = true, ctrl = false, alt = false })
    expect(second.text == "too" and first.state.edit == "kept", "both fields keep their text when the focus goes back to the first")
    ui.handle_event({ kind = "text", text = "!" })
    ui.handle_event({ kind = "action", name = "go_back" })
    expect(first.text == "kept!", "going back keeps the text of a field without on_commit")
    form:close()

    local clicked = ""
    local dialog = ui.window({
        x = 0,
        y = 0,
        modal = true,
        view = function()
            local function make_button(key: string, width: number): ui.Node
                return ui.button({ key, key = key, width = width, on_click = function()
                    clicked = key
                end })
            end
            return ui.column({
                ui.field({ key = "address", width = 200 }),
                ui.row({ enter_first = true, make_button("go", 40), make_button("back", 100) }),
            })
        end,
    })
    dialog:open()
    dialog:focus_first()
    ui.handle_event({ kind = "text", text = "here" })
    ui.handle_event({ kind = "pad_down", name = "dpad_down" })
    expect(dialog.tree.children[1].text == "here", "the D-pad leaves a field, which keeps its text")
    ui.handle_event({ kind = "action", name = "select" })
    expect(clicked == "go", "going down into a row with enter_first goes to its first widget")
    ui.handle_event({ kind = "pad_down", name = "dpad_up" })
    expect(dialog.tree.children[1].state.focused, "the D-pad goes back to the field")
    dialog:close()

    local way = 1
    local binding = ui.window({
        x = 0,
        y = 0,
        modal = true,
        view = function()
            return ui.column({ ui.row({
                ui.button({ "Cross", key = "change", width = 200 }),
                ui.menu({ key = "way", click_only = true, choices = { "a", "b" }, selected = way, on_change = function(i)
                    way = i
                end }),
                ui.button({ "Remove", key = "remove" }),
            }), ui.button({ "Done", width = 240, fill_across = false }) })
        end,
    })
    binding:open()
    binding:focus_first("way")
    ui.handle_event({ kind = "action", name = "select" })
    expect(way == 2, "selecting steps a menu with click_only")
    ui.handle_event({ kind = "pad_down", name = "dpad_right" })
    local row = binding.tree.children[1].children
    expect(way == 2 and row[3].state.focused, "left and right move on from it")
    binding:focus_first("change")
    ui.handle_event({ kind = "pad_down", name = "dpad_right" })
    expect(row[2].state.focused, "right stays in the row, even if a widget below is nearer")
    binding:close()
end

local function check_keyboard()
    local told, committed = "", ""
    local form = ui.window({
        x = 0,
        y = 0,
        modal = true,
        on_back = function(self)
            self.backed = true
        end,
        view = function()
            return ui.column({
                ui.field({ key = "name", on_edit = function(text)
                    told = text
                end }),
                ui.field({ key = "size", text = "5", on_commit = function(text)
                    committed = text
                end }),
            })
        end,
    })
    local function send(e)
        local taken = keyboard.handle_event(e) or ui.handle_event(e)
        keyboard.update()
        return taken
    end
    local function send_buttons(...)
        for _, name in { ... } do
            send({ kind = "pad_down", name = name })
        end
    end
    local function send_select()
        send({ kind = "action", name = "select", pad = true })
    end
    form:open()
    form:focus_first()
    local name, size = form.tree.children[1], form.tree.children[2]
    expect(not send({ kind = "action", name = "select", pad = false }), "Return does not open the keyboard on the screen")
    send_select()
    for _, value in { 0.51, 0.49, 0.52, 0 } do
        send({ kind = "pad_axis", name = "left_trigger", value = value })
    end
    send_select()
    send_buttons("dpad_right")
    send_select()
    expect(told == "Qw", "a gamepad types into the field, and shift is for one letter")
    send_buttons("north", "left_shoulder", "west", "right_shoulder")
    send({ kind = "text", text = "x" })
    expect(told == "Q x", "the buttons type a space, move and delete, and a real keyboard still types")
    send({ kind = "pad_axis", name = "right_trigger", value = 1 })
    expect(size.state.focused, "a trigger is Done, and goes on to the next field")

    send_select()
    send({ kind = "pad_axis", name = "right_trigger", value = 0.8 })
    expect(size.state.focused, "a trigger that was held before does nothing in the keyboard that opens")
    send_buttons("dpad_up", "dpad_up", "dpad_left")
    send_select()
    expect(name.state.focused, "the keys go round at the edges, and the last one is Done too")
    ui.handle_event({ kind = "pad_down", name = "dpad_down", repeated = false })
    send_select()
    send_buttons("dpad_up")
    send_select()
    send({ kind = "action", name = "go_back", pad = true })
    expect(size.state.edit == "51" and size.state.focused, "going back closes the keyboard, and keeps the text")
    send({ kind = "action", name = "go_back", pad = true })
    expect(size.state.edit == "5" and committed ~= "51" and not form.backed, "going back then undoes what was not committed")
    send({ kind = "action", name = "go_back", pad = true })
    expect(form.backed and name.text == "Q x", "and then leaves the window")
    form:close()
end

local function check_repeats()
    local value = 0.5
    local win
    win = ui.window({
        x = 0,
        y = 0,
        modal = true,
        view = function()
            return ui.row({
                ui.button({ "First", key = "first" }),
                ui.slider({ key = "value", value = value, on_change = function(to)
                    value = to
                    win:refresh()
                end }),
            })
        end,
    })
    win:open()
    win:focus_first()
    local function push(repeated)
        ui.handle_event({ kind = "pad_down", name = "dpad_right", repeated = repeated })
    end
    push(false)
    push(true)
    expect(win.tree.children[2].state.focused and value == 0.5, "holding a button to get to a slider does not change it")
    push(false)
    push(true)
    expect(value > 0.59, "holding a button that was pressed on the slider does")
    win:close()
end

check_rows_and_columns()
check_stacks_and_text()
check_refresh()
check_windows()
check_input()
check_widgets()
check_keyboard()
check_repeats()

-- The first one opened has the higher level.
local over = ui.window({ x = 0, y = 0, level = 20, ground = { 1, 0, 0 } })
local under = ui.window({ x = 0, y = 0, ground = { 0, 1, 0 } })
over:open()
under:open()

return {
    frame = function(_facts, width, height)
        if #failed > 0 then
            error(`{#failed} failed:\n` .. table.concat(failed, "\n"))
        end
        ui.draw(width, height)
    end,
}
