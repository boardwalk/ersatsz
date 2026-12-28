-- The window that shows what each button does and lets the player change it.
-- It is open while the game gives it controls to show. The game itself listens
-- for the buttons to bind: see src/bindings/editor.h.

local host = require("@host")
local settings = require("@settings")
local ui = require("@game/interface/ui")
local sections = require("@game/interface/sections")

local panel = {}

-- Called when the player goes back from the window.
panel.on_back = function() end

local TITLE_WIDTH = 130
local BOUND_WIDTH = 260
local SMALL = 12
local WARNING: ui.Color = { 0.95, 0.7, 0.4 }

local DEVICES = { "Keyboard and mouse", "Gamepad" }
local WAYS = { "Press", "Tap", "Hold" }
local WAY_NAMES = { "press", "tap", "hold" }

local current: host.Controls? = nil

-- The page: which device's buttons it shows, and the row of the action that is edited.
local gamepad = false
local edited: string? = nil

local window: ui.Window

-- Lower than the settings' list, so that both windows are about as high.
local layout = sections.make_layout({
    title_width = TITLE_WIDTH,
    list_height = 10 * sections.ROW_HEIGHT,
    on_end = function(step: number)
        window:focus_first(if step < 0 then "device" else "reset")
    end,
})

-- Reads the setting that turns looking up and down round.
local function is_inverted(): boolean
    for _, section in settings.list() do
        if section.name == "camera" then
            for _, setting in section.settings do
                if setting.kind == "boolean" and setting.key == "stick_invert" then
                    return setting.value
                end
            end
        end
    end
    return false
end

local function get_device(): string
    return if gamepad then "gamepad" else "keyboard"
end

local function get_bindings(control: host.Control): host.DeviceBindings
    return if gamepad then control.gamepad else control.keyboard
end

local function get_key(control: host.Control): string
    return `{control.layer}.{control.name}`
end

local function find_edited(): host.Control?
    if current and edited then
        for _, group in current.groups do
            for _, control in group.controls do
                if get_key(control) == edited then
                    return control
                end
            end
        end
    end
    return nil
end

local function is_shared(bindings: host.DeviceBindings): boolean
    for _, bound in bindings.bound do
        if bound.shared ~= "" then
            return true
        end
    end
    return false
end

local function refresh()
    local control = find_edited()
    window.title = if control then control.title else "Controls"
    window:refresh()
end

local function start_editing(key: string)
    edited = key
    refresh()
    window:focus_first()
end

local function stop_editing()
    local key = edited
    edited = nil
    refresh()
    layout.focus(key)
end

local function make_rows(group: host.ControlGroup): { sections.Row }
    local rows: { sections.Row } = {}
    for _, control in group.controls do
        local key, bindings = get_key(control), get_bindings(control)
        table.insert(rows, {
            key = key,
            title = control.title,
            help = control.help,
            changed = bindings.changed,
            control = ui.button({
                if bindings.label == "" then "Nothing" else bindings.label,
                key = key,
                width = BOUND_WIDTH,
                color = if is_shared(bindings) then WARNING else nil,
                on_click = function()
                    start_editing(key)
                end,
            }),
        })
    end
    return rows
end

local function is_any_changed(group: host.ControlGroup): boolean
    for _, control in group.controls do
        if get_bindings(control).changed then
            return true
        end
    end
    return false
end

local function make_list_page(controls: host.Controls): { ui.Node }
    local list: { sections.Section } = {}
    for _, group in controls.groups do
        table.insert(list, {
            title = group.name,
            help = group.help,
            changed = is_any_changed(group),
            make_rows = function()
                return make_rows(group)
            end,
        })
    end
    local nodes: { ui.Node } = {
        ui.menu({
            key = "device",
            choices = DEVICES,
            selected = if gamepad then 2 else 1,
            width = 240,
            fill_across = false,
            on_change = function(index: number)
                gamepad = index == 2
                window:refresh()
            end,
        }),
        layout.make_view(list),
    }
    local buttons: ui.GroupProps = {
        key = "buttons",
        gap = 8,
        ui.button({
            "Reset all",
            key = "reset",
            on_click = function()
                host.request({ what = "reset_controls", device = get_device() })
            end,
        }),
    }
    if gamepad then
        table.insert(
            buttons,
            ui.button({
                "Swap sticks",
                key = "swap",
                on_click = function()
                    host.request({ what = "swap_sticks" })
                end,
            })
        )
        table.insert(
            buttons,
            ui.checkbox({
                "Invert look",
                key = "invert",
                checked = is_inverted(),
                on_change = function(on: boolean)
                    settings.set("camera", "stick_invert", on, true)
                    window:refresh()
                end,
            })
        )
    end
    table.insert(nodes, ui.row(buttons))
    return nodes
end

local function start_binding(control: host.Control, which: number)
    host.request({ what = "bind", layer = control.layer, name = control.name, device = get_device(), which = which })
end

local function make_binding_row(control: host.Control, which: number, bound: host.Bound): ui.Node
    local row: ui.GroupProps = {
        gap = 8,
        ui.button({
            bound.label,
            key = "change",
            width = 230,
            on_click = function()
                start_binding(control, which)
            end,
        }),
    }
    if bound.way ~= "" then
        table.insert(
            row,
            ui.menu({
                key = "way",
                click_only = true,
                choices = WAYS,
                selected = table.find(WAY_NAMES, bound.way) or 1,
                width = 130,
                on_change = function(index: number)
                    host.request({
                        what = "set_way",
                        layer = control.layer,
                        name = control.name,
                        device = get_device(),
                        which = which,
                        way = WAY_NAMES[index],
                    })
                end,
            })
        )
    end
    if not bound.needed then
        table.insert(
            row,
            ui.button({
                "Remove",
                key = "remove",
                on_click = function()
                    host.request({
                        what = "unbind",
                        layer = control.layer,
                        name = control.name,
                        device = get_device(),
                        which = which,
                    })
                end,
            })
        )
    end
    local lines: ui.GroupProps = { gap = 2, key = which, ui.row(row) }
    if bound.shared ~= "" then
        table.insert(lines, ui.text({ `Also used for: {bound.shared}`, size = SMALL, color = WARNING }))
    end
    return ui.column(lines)
end

local function make_edit_page(control: host.Control): { ui.Node }
    local nodes: { ui.Node } = { ui.text({ control.help, key = "help", color = ui.theme.dim }) }
    local bindings = get_bindings(control)
    for which, bound in bindings.bound do
        table.insert(nodes, make_binding_row(control, which, bound))
    end
    local buttons: ui.GroupProps = {
        key = "buttons",
        gap = 8,
        ui.button({
            "Add",
            key = "add",
            on_click = function()
                start_binding(control, 0)
            end,
        }),
    }
    if bindings.changed then
        table.insert(
            buttons,
            ui.button({
                "Reset",
                key = "reset",
                on_click = function()
                    host.request({
                        what = "reset_control",
                        layer = control.layer,
                        name = control.name,
                        device = get_device(),
                    })
                end,
            })
        )
    end
    table.insert(
        buttons,
        ui.button({
            "Done",
            key = "done",
            on_click = stop_editing,
        })
    )
    table.insert(nodes, ui.row(buttons))
    return nodes
end

-- Shown while the game waits for a button.
local function make_waiting_page(listening: host.Listening): { ui.Node }
    return {
        ui.text({ listening.prompt, key = "prompt" }),
        ui.text({ `Hold others first to use them together. Cancels in {listening.left}.`, key = "left", size = SMALL, color = ui.theme.dim }),
    }
end

local function make_view(): ui.Node
    local column: ui.GroupProps = { gap = 10, width = sections.WIDTH }
    local controls = current
    if controls == nil then
        return ui.column(column)
    end
    local control = find_edited()
    local nodes = if controls.listening
        then make_waiting_page(controls.listening)
        elseif control then make_edit_page(control)
        else make_list_page(controls)
    for _, node in nodes do
        table.insert(column, node)
    end
    if controls.told ~= "" then
        table.insert(column, ui.text({ controls.told, key = "told", color = WARNING }))
    end
    return ui.column(column)
end

local function go_back()
    if current and current.listening then
        host.request({ what = "stop_binding" })
    elseif edited then
        stop_editing()
    elseif not layout.go_back() then
        panel.close()
        panel.on_back()
    end
end

window = ui.window({
    title = "Controls",
    modal = true,
    level = 20,
    view = make_view,
    on_close = function()
        panel.close()
    end,
    on_back = go_back,
})
layout.window = window

-- Asks the game, which then gives this window its controls.
function panel.open()
    host.request({ what = "show_controls" })
end

function panel.is_open(): boolean
    return window:is_open()
end

-- Returns false if it was not open.
function panel.close(): boolean
    if not window:is_open() then
        return false
    end
    window:close()
    current = nil
    host.request({ what = "close_controls" })
    return true
end

function panel.update(controls: host.Controls?)
    if controls == nil then
        if window:is_open() then
            window:close()
        end
        current = nil
        return
    end
    local was = current
    if was == nil then
        gamepad, edited = controls.device == "gamepad", nil
    end
    local moved = edited == nil and window:is_open() and layout.update()
    if was ~= nil and not moved and ui.is_equal(controls, was) then
        return
    end
    current = controls
    if window:is_open() then
        refresh()
    else
        window.title = "Controls"
        window:open()
    end
    if was == nil then
        layout.focus()
    elseif (was.listening == nil) ~= (controls.listening == nil) then
        window:focus_first()
    elseif edited and not ui.has_focus(window.tree) then
        -- Remove and Reset can take themselves away.
        window:focus_first()
    end
end

return panel
