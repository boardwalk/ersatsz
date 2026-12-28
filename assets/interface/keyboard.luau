-- The keyboard on the screen, for typing with a gamepad. It opens when a gamepad
-- selects a text field, and types into the field that has the focus.

local host = require("@host")
local ui = require("@game/interface/ui")

local keyboard = {}

local KEY = 38
local GAP = 4
local COLUMNS = 10
local WIDTH = COLUMNS * KEY + (COLUMNS - 1) * GAP

local LETTERS = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm.:_" }
local SYMBOLS = { "1234567890", "!?@#$%&*+=", "()[]{}<>/\\", ",;'\"`~^|.-" }
-- The last row, where each key is as wide as two others.
local COMMANDS = { "shift", "symbols", "space", "delete", "done" }
local LAST_ROW = #LETTERS + 1

local MOVES: { [string]: { number } } = {
    dpad_up = { 0, -1 },
    dpad_down = { 0, 1 },
    dpad_left = { -1, 0 },
    dpad_right = { 1, 0 },
}
-- A trigger is pulled when it passes the first, until it is back at the second.
local PULLED, RELEASED = 0.5, 0.4
local TRIGGERS: { [string]: string } = { left_trigger = "shift", right_trigger = "done" }
local BUTTONS: { [string]: string } = {
    west = "delete",
    north = "space",
    left_shoulder = "left",
    right_shoulder = "right",
}

local row, column = 2, 1
local symbols = false
-- "once" is only for the next letter.
local shift: "off" | "once" | "locked" = "off"
local pulled: { [string]: boolean } = {}

local window: ui.Window

local function send_key(name: string)
    ui.handle_event({ kind = "key_down", name = name, repeated = false, shift = false, ctrl = false, alt = false })
end

local function insert_text(text: string)
    ui.handle_event({ kind = "text", text = text })
    if shift == "once" then
        shift = "off"
    end
end

local commands: { [string]: () -> () } = {
    shift = function()
        shift = if shift == "off" then "once" elseif shift == "once" then "locked" else "off"
    end,
    symbols = function()
        symbols = not symbols
    end,
    space = function()
        insert_text(" ")
    end,
    delete = function()
        send_key("backspace")
    end,
    left = function()
        send_key("left")
    end,
    right = function()
        send_key("right")
    end,
    -- Goes on to the next widget, as Tab does.
    done = function()
        window:close()
        send_key("tab")
    end,
}

local function get_characters(which: number): string
    local characters = (if symbols then SYMBOLS else LETTERS)[which]
    return if shift ~= "off" and not symbols then string.upper(characters) else characters
end

local function get_command_index(): number
    return (column + 1) // 2
end

local function use_key()
    if row == LAST_ROW then
        commands[COMMANDS[get_command_index()]]()
    else
        insert_text(string.sub(get_characters(row), column, column))
    end
end

-- Goes round at the edges. The last row keeps the column, for going back up.
local function move(dx: number, dy: number)
    row = (row - 1 + dy) % LAST_ROW + 1
    if row == LAST_ROW and dx ~= 0 then
        column = (get_command_index() - 1 + dx) % #COMMANDS * 2 + 1
    else
        column = (column - 1 + dx) % COLUMNS + 1
    end
end

local function get_command_title(command: string): string
    if command == "shift" then
        return if shift == "locked" then "SHIFT" else "Shift"
    elseif command == "symbols" then
        return if symbols then "Letters" else "Symbols"
    end
    return string.upper(string.sub(command, 1, 1)) .. string.sub(command, 2)
end

local function make_key(words: string, width: number, chosen: boolean, on_click: (ui.Node) -> ()): ui.Node
    return ui.button({
        words,
        width = width,
        height = KEY,
        lit = chosen,
        color = if chosen then ui.theme.field.ground else nil,
        on_click = on_click,
    })
end

local function make_character_row(which: number): ui.Node
    local keys: ui.GroupProps = { gap = GAP }
    local characters = get_characters(which)
    for i = 1, COLUMNS do
        local character = string.sub(characters, i, i)
        table.insert(
            keys,
            make_key(character, KEY, row == which and column == i, function()
                row, column = which, i
                insert_text(character)
            end)
        )
    end
    return ui.row(keys)
end

local function make_command_row(): ui.Node
    local keys: ui.GroupProps = { gap = GAP }
    for i, command in COMMANDS do
        local chosen = row == LAST_ROW and get_command_index() == i
        table.insert(
            keys,
            make_key(get_command_title(command), 2 * KEY + GAP, chosen, function()
                row, column = LAST_ROW, 2 * i - 1
                commands[command]()
            end)
        )
    end
    return ui.row(keys)
end

window = ui.window({
    anchor = "bottom",
    margin = 24,
    level = 30,
    keep_typing = true,
    view = function(): ui.Node
        local rows: ui.GroupProps = { gap = GAP }
        local field = ui.get_typed()
        if field then
            table.insert(rows, ui.echo(field, WIDTH))
        end
        for which = 1, #LETTERS do
            table.insert(rows, make_character_row(which))
        end
        table.insert(rows, make_command_row())
        return ui.column(rows)
    end,
})

local function open(field: ui.Node)
    row, column = 2, 1
    symbols, shift = false, "off"
    window.title = field.label or "Text"
    window:open()
end

-- Returns the command of a trigger that was just pulled.
local function follow_trigger(e: host.PadAxis): string?
    local was = pulled[e.name]
    pulled[e.name] = e.value > (if was then RELEASED else PULLED)
    return if pulled[e.name] and not was then TRIGGERS[e.name] else nil
end

-- Call this before ui.handle_event, for every event: a trigger can be held from before
-- the keyboard opens.
function keyboard.handle_event(e: host.Event): boolean
    local triggered = if e.kind == "pad_axis" then follow_trigger(e) else nil
    local field = ui.get_typed()
    if field == nil then
        return false
    elseif not window:is_open() then
        if e.kind == "action" and e.name == "select" and e.pad then
            open(field)
            return true
        end
        return false
    end
    if e.kind == "action" then
        if e.name == "go_back" then
            window:close()
            return true
        elseif e.name == "select" and e.pad then
            use_key()
            return true
        end
        return false
    elseif e.kind == "pad_down" then
        local way, command = MOVES[e.name], BUTTONS[e.name]
        if way then
            move(way[1], way[2])
        elseif command then
            commands[command]()
        end
        return true
    elseif e.kind == "pad_axis" then
        if triggered then
            commands[triggered]()
        end
        return true
    end
    return false
end

-- Call this every frame. Closes when the field loses the focus.
function keyboard.update()
    if not window:is_open() then
        return
    elseif ui.get_typed() == nil then
        window:close()
    else
        window:refresh()
    end
end

return keyboard
