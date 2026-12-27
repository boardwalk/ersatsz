-- The window that shows and changes the client's settings. A change takes effect at
-- once, unless the setting is only read at the start, and is saved. A slider's is saved
-- when it is released, and its number can be typed instead.

local ui = require("@game/interface/ui")
local sections = require("@game/interface/sections")
local settings = require("@settings")

local panel = {}

-- Called when the player goes back from the window.
panel.on_back = function() end

local TITLE_WIDTH = 190
local CONTROL_WIDTH = 200
local VALUE_WIDTH = 64
-- At most this many steps from one end of a slider to the other, dragging it or with
-- the keys. Typing the number reaches the values between.
local SLIDER_STEPS = 125
local KEY_STEPS = 25
-- The count of changes when the window was last refreshed.
local seen = -1

local layout = sections.make_layout({ title_width = TITLE_WIDTH, list_height = 12 * sections.ROW_HEIGHT })

local function refresh()
    if layout.window then
        layout.window:refresh()
    end
end

local function format_name(key: string): string
    return (string.gsub(key, "_", " "))
end

local function format_number(value: number): string
    return string.format("%.7g", value)
end

-- The lowest of 1, 2, 5, 10, 20 and so on, or 0.5, 0.2 and so on, that divides the
-- range into `count` steps at most.
local function choose_step(setting: settings.NumberSetting, count: number): number
    local least = (setting.max - setting.min) / count
    local power = 10 ^ math.floor(math.log10(least))
    local step = 10 * power
    for _, times in { 5, 2, 1 } do
        if times * power >= least then
            step = times * power
        end
    end
    return if setting.whole then math.max(step, 1) else step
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
        local function commit(text: string)
            local typed = tonumber(text)
            if typed and text ~= format_number(setting.value) then
                set(math.clamp(typed, setting.min, setting.max), true)
            else
                refresh()
            end
        end
        return ui.row({
            gap = 8,
            ui.slider({
                key = setting.key,
                value = setting.value,
                min = setting.min,
                max = setting.max,
                step = choose_step(setting, SLIDER_STEPS),
                key_step = choose_step(setting, KEY_STEPS),
                width = CONTROL_WIDTH - VALUE_WIDTH - 8,
                on_change = function(value: number)
                    set(value, false)
                end,
                on_release = function(value: number)
                    set(value, true)
                end,
            }),
            ui.field({
                key = "value",
                text = format_number(setting.value),
                width = VALUE_WIDTH,
                select_all = true,
                on_commit = commit,
            }),
        })
    elseif setting.kind == "boolean" then
        return ui.checkbox({
            if setting.value then "on" else "off",
            key = setting.key,
            checked = setting.value,
            width = CONTROL_WIDTH,
            on_change = function(on: boolean)
                set(on, true)
            end,
        })
    end
    return ui.menu({
        key = setting.key,
        choices = setting.names,
        selected = find_index(setting.names, setting.value),
        width = CONTROL_WIDTH,
        on_change = function(_: number, choice: string)
            set(choice, true)
        end,
    })
end

local function make_rows(section: settings.Section): { sections.Row }
    local rows: { sections.Row } = {}
    for _, setting in section.settings do
        table.insert(rows, {
            key = setting.key,
            title = format_name(setting.key),
            help = setting.help .. (if setting.at_start then "\n(at the next start)" else ""),
            changed = setting.value ~= setting.default,
            control = make_control(section.name, setting),
        })
    end
    return rows
end

local function is_any_changed(section: settings.Section): boolean
    for _, setting in section.settings do
        if setting.value ~= setting.default then
            return true
        end
    end
    return false
end

local function make_view(): ui.Node
    local list: { sections.Section } = {}
    for _, section in settings.list() do
        table.insert(list, {
            title = string.gsub(format_name(section.name), "^%l", string.upper),
            help = section.help,
            changed = is_any_changed(section),
            make_rows = function()
                return make_rows(section)
            end,
        })
    end
    return layout.make_view(list)
end

local window = ui.window({
    title = "Settings",
    modal = true,
    level = 20,
    view = make_view,
    on_close = function(w: ui.Window)
        w:close()
    end,
    on_back = function(w: ui.Window)
        if not layout.go_back() then
            w:close()
            panel.on_back()
        end
    end,
})
layout.window = window

function panel.open()
    seen = settings.count_changes()
    window:open()
    layout.focus()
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

-- Shows changes made in the settings file, and the help of another setting.
function panel.update()
    if not window:is_open() then
        return
    end
    if layout.update() or settings.count_changes() ~= seen then
        seen = settings.count_changes()
        window:refresh()
    end
end

return panel
