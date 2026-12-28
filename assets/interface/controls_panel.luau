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

-- The row of the action that was edited last, to go back to.
local chosen: string? = nil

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

local function make_rows(group: host.ControlGroup): { sections.Row }
    local rows: { sections.Row } = {}
    for _, control in group.controls do
        local key = `{control.layer}.{control.name}`
        table.insert(rows, {
            key = key,
            title = control.title,
            help = control.help,
            changed = control.changed,
            control = ui.button({
                if control.bound == "" then "Nothing" else control.bound,
                key = key,
                width = BOUND_WIDTH,
                color = if control.shared then WARNING else nil,
                on_click = function()
                    chosen = key
                    host.request({ what = "edit_control", layer = control.layer, name = control.name })
                end,
            }),
        })
    end
    return rows
end

local function is_any_changed(group: host.ControlGroup): boolean
    for _, control in group.controls do
        if control.changed then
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
    local gamepad = controls.device == "gamepad"
    local nodes: { ui.Node } = {
        ui.menu({
            key = "device",
            choices = DEVICES,
            selected = if gamepad then 2 else 1,
            width = 240,
            fill_across = false,
            on_change = function(index: number)
                host.request({ what = "controls_device", device = if index == 2 then "gamepad" else "keyboard" })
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
                host.request({ what = "reset_controls" })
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

local function make_binding_row(which: number, bound: host.Bound): ui.Node
    local row: ui.GroupProps = {
        gap = 8,
        ui.button({
            bound.label,
            key = "change",
            width = 230,
            on_click = function()
                host.request({ what = "bind", which = which })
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
                    host.request({ what = "set_way", which = which, way = WAY_NAMES[index] })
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
                    host.request({ what = "unbind", which = which })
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

local function make_edit_page(edited: host.EditedControl): { ui.Node }
    local nodes: { ui.Node } = { ui.text({ edited.help, key = "help", color = ui.theme.dim }) }
    for which, bound in edited.bound do
        table.insert(nodes, make_binding_row(which, bound))
    end
    local buttons: ui.GroupProps = {
        key = "buttons",
        gap = 8,
        ui.button({
            "Add",
            key = "add",
            on_click = function()
                host.request({ what = "bind", which = 0 })
            end,
        }),
    }
    if edited.changed then
        table.insert(
            buttons,
            ui.button({
                "Reset",
                key = "reset",
                on_click = function()
                    host.request({ what = "reset_control" })
                end,
            })
        )
    end
    table.insert(
        buttons,
        ui.button({
            "Done",
            key = "done",
            on_click = function()
                host.request({ what = "done_control" })
            end,
        })
    )
    table.insert(nodes, ui.row(buttons))
    return nodes
end

-- Shown while the game waits for a button.
local function make_waiting_page(edited: host.EditedControl): { ui.Node }
    return {
        ui.text({ edited.asked, key = "asked" }),
        ui.text({ `Hold others first to use them together. Cancels in {edited.left}.`, key = "left", size = SMALL, color = ui.theme.dim }),
    }
end

local function make_view(): ui.Node
    local column: ui.GroupProps = { gap = 10, width = sections.WIDTH }
    local controls = current
    if controls == nil then
        return ui.column(column)
    end
    local edited = controls.editing
    local nodes = if edited == nil
        then make_list_page(controls)
        elseif edited.asked ~= "" then make_waiting_page(edited)
        else make_edit_page(edited)
    for _, node in nodes do
        table.insert(column, node)
    end
    if controls.told ~= "" then
        table.insert(column, ui.text({ controls.told, key = "told", color = WARNING }))
    end
    return ui.column(column)
end

local function go_back()
    local edited = if current then current.editing else nil
    if edited == nil then
        if not layout.go_back() then
            panel.close()
            panel.on_back()
        end
    elseif edited.asked ~= "" then
        host.request({ what = "stop_binding" })
    else
        host.request({ what = "done_control" })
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

-- Tells pages apart, to focus the first widget on a new one.
local function get_page_key(controls: host.Controls): string
    local edited = controls.editing
    return if edited then `{edited.title}{edited.asked ~= ""}` else ""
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
    local moved = controls.editing == nil and window:is_open() and layout.update()
    if was ~= nil and not moved and ui.is_equal(controls, was) then
        return
    end
    current = controls
    local edited = controls.editing
    window.title = if edited then edited.title else "Controls"
    if window:is_open() then
        window:refresh()
    else
        window:open()
    end
    if was == nil then
        layout.focus()
    elseif get_page_key(was) ~= get_page_key(controls) then
        if edited then
            window:focus_first()
        else
            layout.focus(chosen)
        end
    end
end

return panel
