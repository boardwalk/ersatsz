-- The window that shows and changes the client's settings, one section at a
-- time. A change takes effect at once, unless the setting is only read at the
-- start, and is saved. A slider's is saved when it is released.

local ui = require("@game/interface/ui")
local settings = require("@settings")

local panel = {}

-- Called when the player goes back from the window.
panel.on_back = function() end

local LABEL_WIDTH = 190
local CONTROL_WIDTH = 200
local VALUE_WIDTH = 56
local HELP_SIZE = 12

-- The name of the section shown.
local shown: string? = nil
-- The count of changes when the window was last refreshed.
local seen = -1

-- Set once the window is made, further down.
local win: ui.Window? = nil

local function refresh()
    if win then
        win:refresh()
    end
end

local function format_name(key: string): string
    return (string.gsub(key, "_", " "))
end

local function format_number(value: number): string
    return string.format("%.3g", value)
end

local function find_index(list: { string }, value: string?): number
    return if value then table.find(list, value) or 1 else 1
end

local function make_control(section: string, setting: settings.Setting): ui.Node
    local function set(value: number | boolean | string, keep: boolean)
        local ok, why = settings.set(section, setting.key, value, keep)
        if not ok then
            print(`settings panel: {section}.{setting.key}: {why}`)
        end
        refresh()
    end
    if setting.kind == "number" then
        return ui.row({
            gap = 8,
            ui.slider({
                value = setting.value,
                min = setting.min,
                max = setting.max,
                width = CONTROL_WIDTH - VALUE_WIDTH - 8,
                on_change = function(value: number)
                    set(value, false)
                end,
                on_release = function(value: number)
                    set(value, true)
                end,
            }),
            ui.text({ format_number(setting.value), width = VALUE_WIDTH, align = "right" }),
        })
    elseif setting.kind == "boolean" then
        return ui.checkbox({
            if setting.value then "on" else "off",
            checked = setting.value,
            width = CONTROL_WIDTH,
            on_change = function(on: boolean)
                set(on, true)
            end,
        })
    end
    return ui.menu({
        choices = setting.names,
        selected = find_index(setting.names, setting.value),
        width = CONTROL_WIDTH,
        on_change = function(_: number, choice: string)
            set(choice, true)
        end,
    })
end

local function make_row(section: string, setting: settings.Setting): ui.Node
    local name = format_name(setting.key)
    if setting.value ~= setting.default then
        name ..= " *"
    end
    local lines: ui.GroupProps = {
        gap = 2,
        key = setting.key,
        ui.row({
            gap = 8,
            ui.text({ name, width = LABEL_WIDTH }),
            make_control(section, setting),
        }),
    }
    local help = setting.help
    if setting.at_start then
        help ..= " (at the next start)"
    end
    for line in string.gmatch(help, "[^\n]+") do
        table.insert(lines, ui.text({ line, size = HELP_SIZE, color = ui.theme.dim }))
    end
    table.insert(lines, ui.space({ height = 6 }))
    return ui.column(lines)
end

local function make_view(): ui.Node
    local sections = settings.list()
    local names: { string } = {}
    for _, section in sections do
        table.insert(names, section.name)
    end
    local index = find_index(names, shown)
    local section = sections[index]
    shown = section.name
    local rows: ui.ListProps = { max_height = 420, gap = 0 }
    for _, setting in section.settings do
        table.insert(rows, make_row(section.name, setting))
    end
    local top: ui.GroupProps = { gap = 10 }
    table.insert(
        top,
        ui.menu({
            choices = names,
            selected = index,
            width = 240,
            fill_across = false,
            on_change = function(_: number, name: string)
                shown = name
                refresh()
            end,
        })
    )
    local about: ui.GroupProps = { gap = 2 }
    for line in string.gmatch(section.help, "[^\n]+") do
        table.insert(about, ui.text({ line, color = ui.theme.dim }))
    end
    table.insert(top, ui.column(about))
    table.insert(top, ui.list(rows))
    table.insert(top, ui.text({ "* changed from the default", size = HELP_SIZE, color = ui.theme.dim }))
    return ui.column(top)
end

local window = ui.window({
    title = "Settings",
    width = 580,
    modal = true,
    level = 20,
    view = make_view,
    on_close = function(w: ui.Window)
        w:close()
    end,
    on_back = function(w: ui.Window)
        w:close()
        panel.on_back()
    end,
})
win = window

function panel.open()
    seen = settings.count_changes()
    window:open()
    window:focus_first()
end

-- Returns false if it was not open.
function panel.close(): boolean
    if not window:is_open() then
        return false
    end
    window:close()
    return true
end

function panel.is_open(): boolean
    return window:is_open()
end

-- Shows changes made in the settings file.
function panel.update()
    if window:is_open() and settings.count_changes() ~= seen then
        seen = settings.count_changes()
        window:refresh()
    end
end

return panel
