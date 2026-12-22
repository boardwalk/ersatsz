-- A window to see which button does what, on the keyboard and mouse or on a
-- gamepad, and to change it: everything the player can do, and then the one
-- of them they choose. It is open while the client says so (the fact
-- controls), and what is chosen is asked of the game, which hears for itself
-- what is pressed to be bound (src/bindings/editor.h).
--
--   local controls = require("./controls_panel")
--   controls.frame(facts.controls)   once a frame: opens it, brings it up to
--                                    date, and closes it, as the fact says
--   controls.open()                  asks for it
--   controls.is_open()
--   controls.close()                 has done with it, and gives whether it
--                                    was open

local host = require("@host")
local settings = require("@settings")
local ui = require("./ui")

local panel = {}

-- Called when the player goes back from the window.
panel.on_back = function() end

local WIDTH = 560
local NAME_WIDTH = 200
local SMALL = 12
local WARNING: ui.Color = { 0.95, 0.7, 0.4 }

local DEVICES = { "Keyboard and mouse", "Gamepad" }
local WAYS = { "Press", "Tap", "Hold" }
local WAY_NAMES = { "press", "tap", "hold" }

local now: host.Controls? = nil

local window: ui.Window

-- The setting that turns looking up and down the other way round.
local function inverted(): boolean
    for _, section in settings.list() do
        if section.name == "camera" then
            for _, setting in section.settings do
                if setting.kind == "truth" and setting.key == "stick_invert" then
                    return setting.value
                end
            end
        end
    end
    return false
end

local function row_of(control: host.Control): ui.Node
    return ui.row({
        gap = 8,
        key = `{control.layer}.{control.name}`,
        ui.text({ if control.changed then `{control.title} *` else control.title, width = NAME_WIDTH }),
        ui.button({
            if control.bound == "" then "Nothing" else control.bound,
            key = "bound",
            width = WIDTH - NAME_WIDTH - 60,
            color = if control.shared then WARNING else nil,
            on_click = function()
                host.request({ what = "edit_control", layer = control.layer, name = control.name })
            end,
        }),
    })
end

-- Everything there is to do, by where it is done.
local function all_page(controls: host.Controls): { ui.Node }
    local rows: ui.ListProps = { key = "all", max_height = 400, gap = 4 }
    for _, group in controls.groups do
        table.insert(rows, ui.text({ group.name, key = group.name, color = ui.theme.dim }))
        for _, control in group.controls do
            table.insert(rows, row_of(control))
        end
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
        ui.list(rows),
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
                checked = inverted(),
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

-- One of the things a control is bound to: what it is, how it is pressed,
-- and what else it does.
local function bound_row(which: number, bound: host.Bound): ui.Node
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

-- The control being changed.
local function one_page(edited: host.EditedControl): { ui.Node }
    local nodes: { ui.Node } = { ui.text({ edited.help, key = "help", color = ui.theme.dim }) }
    for which, bound in edited.bound do
        table.insert(nodes, bound_row(which, bound))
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

-- Waiting for something to be pressed, which nothing here hears.
local function asked_page(edited: host.EditedControl): { ui.Node }
    return {
        ui.text({ edited.asked, key = "asked" }),
        ui.text({ `Hold others first to use them together. Cancels in {edited.left}.`, key = "left", size = SMALL, color = ui.theme.dim }),
    }
end

local function view(): ui.Node
    local column: ui.GroupProps = { gap = 10 }
    local controls = now
    if controls == nil then
        return ui.column(column)
    end
    local edited = controls.editing
    local nodes = if edited == nil
        then all_page(controls)
        elseif edited.asked ~= "" then asked_page(edited)
        else one_page(edited)
    for _, node in nodes do
        table.insert(column, node)
    end
    if controls.told ~= "" then
        table.insert(column, ui.text({ controls.told, key = "told", color = WARNING }))
    end
    return ui.column(column)
end

local function back()
    local edited = if now then now.editing else nil
    if edited == nil then
        panel.close()
        panel.on_back()
    elseif edited.asked ~= "" then
        host.request({ what = "stop_binding" })
    else
        host.request({ what = "done_control" })
    end
end

window = ui.window({
    title = "Controls",
    width = WIDTH,
    modal = true,
    level = 20,
    view = view,
    on_close = function()
        panel.close()
    end,
    on_back = back,
})

function panel.open()
    host.request({ what = "show_controls" })
end

function panel.is_open(): boolean
    return window:is_open()
end

function panel.close(): boolean
    if not window:is_open() then
        return false
    end
    window:close()
    now = nil
    host.request({ what = "close_controls" })
    return true
end

-- Which page the window is at, to give the first thing in one just turned to
-- the focus.
local function page_of(controls: host.Controls): string
    local edited = controls.editing
    return if edited then `{edited.title}{edited.asked ~= ""}` else ""
end

function panel.frame(controls: host.Controls?)
    if controls == nil then
        if window:is_open() then
            window:close()
        end
        now = nil
        return
    end
    local was = now
    if was ~= nil and ui.same(controls, was) then
        return
    end
    now = controls
    local edited = controls.editing
    window.title = if edited then edited.title else "Controls"
    if window:is_open() then
        window:refresh()
    else
        window:open()
    end
    if was == nil or page_of(was) ~= page_of(controls) then
        window:focus_first()
    end
end

return panel
