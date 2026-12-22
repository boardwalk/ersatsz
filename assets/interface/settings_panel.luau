-- A window to see the client's settings and change them while the game
-- runs: a section at a time, each setting with what it does, a slider for a
-- number, a checkbox for true or false, and a menu for a choice. A change is
-- in force at once (at the next start for a setting read only then) and is
-- written to the settings file; a slider's is written once it is let go.
--
--   local panel = require("./settings_panel")
--   panel.toggle()                 opens it, or closes it
--   panel.frame(may_add_player)    once a frame: brings it up to date when
--                                  the settings change by their file, or
--                                  whether another player may join does
--
-- Another player is added from here too, when there is room for one, and the
-- controls are changed.

local host = require("@host")
local ui = require("./ui")
local controls_panel = require("./controls_panel")
local settings = require("@settings")

local panel = {}

local LABEL_WIDTH = 190
local CONTROL_WIDTH = 200
local VALUE_WIDTH = 56
local HELP_SIZE = 12

-- The section shown, by name; and the settings' count of changes when the
-- window was last brought up to date.
local shown: string? = nil
local seen = -1
local may_add = false

-- The window, once it is made: what changes a setting shows it again.
local win: ui.Window? = nil

local function refresh()
    if win then
        win:refresh()
    end
end

local function words_of(key: string): string
    return (string.gsub(key, "_", " "))
end

local function number_text(value: number): string
    return string.format("%.3g", value)
end

local function index_of(list: { string }, value: string?): number
    return if value then table.find(list, value) or 1 else 1
end

-- The control that changes a setting, by its kind.
local function control(section: string, setting: settings.Setting): ui.Node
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
            ui.text({ number_text(setting.value), width = VALUE_WIDTH, align = "right" }),
        })
    elseif setting.kind == "truth" then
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
        selected = index_of(setting.names, setting.value),
        width = CONTROL_WIDTH,
        on_change = function(_: number, choice: string)
            set(choice, true)
        end,
    })
end

-- A setting: its name and its control, and under them what it does.
local function row(section: string, setting: settings.Setting): ui.Node
    local name = words_of(setting.key)
    if setting.value ~= setting.default then
        name ..= " *"
    end
    local lines: ui.GroupProps = {
        gap = 2,
        key = setting.key,
        ui.row({
            gap = 8,
            ui.text({ name, width = LABEL_WIDTH }),
            control(section, setting),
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

local function view(): ui.Node
    local sections = settings.list()
    local names: { string } = {}
    for _, section in sections do
        table.insert(names, section.name)
    end
    local index = index_of(names, shown)
    local section = sections[index]
    shown = section.name
    local rows: ui.ListProps = { max_height = 420, gap = 0 }
    for _, setting in section.settings do
        table.insert(rows, row(section.name, setting))
    end
    local top: ui.GroupProps = { gap = 10 }
    local first: ui.GroupProps = { gap = 8, key = "first" }
    if may_add then
        table.insert(
            first,
            ui.button({
                "Add a player",
                key = "add_player",
                width = 240,
                on_click = function()
                    if win then
                        win:close()
                    end
                    host.request({ what = "add_player" })
                end,
            })
        )
    end
    table.insert(
        first,
        ui.button({
            "Controls",
            key = "controls",
            width = 240,
            on_click = function()
                if win then
                    win:close()
                end
                controls_panel.open()
            end,
        })
    )
    table.insert(top, ui.row(first))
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
    table.insert(top, ui.text({ "* not as it is by default", size = HELP_SIZE, color = ui.theme.dim }))
    return ui.column(top)
end

local window = ui.window({
    title = "Settings",
    width = 580,
    modal = true,
    level = 20,
    view = view,
    on_close = function(w: ui.Window)
        w:close()
    end,
    on_back = function(w: ui.Window)
        w:close()
    end,
})
win = window

controls_panel.on_back = function()
    panel.toggle()
end

function panel.toggle()
    if controls_panel.close() then
        return
    end
    if window:is_open() then
        window:close()
    else
        seen = settings.changes()
        window:open()
    end
end

function panel.frame(may_add_player: boolean)
    local changed = settings.changes() ~= seen or may_add_player ~= may_add
    may_add = may_add_player
    if window:is_open() and changed then
        seen = settings.changes()
        window:refresh()
    end
end

return panel
