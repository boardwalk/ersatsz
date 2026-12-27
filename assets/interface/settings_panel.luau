-- The window that shows and changes the client's settings: the sections on the
-- left, and the settings of one of them on the right. A change takes effect at
-- once, unless the setting is only read at the start, and is saved. A slider's
-- is saved when it is released, and its number can be typed instead.

local ui = require("@game/interface/ui")
local settings = require("@settings")

local panel = {}

-- Called when the player goes back from the window.
panel.on_back = function() end

local LABEL_WIDTH = 190
local CONTROL_WIDTH = 200
local VALUE_WIDTH = 64
-- At most this many steps from one end of a slider to the other, dragging it or with
-- the keys. Typing the number reaches the values between.
local SLIDER_STEPS = 125
local KEY_STEPS = 25
local ROW_HEIGHT = 32
local LIST_HEIGHT = 12 * ROW_HEIGHT
local SECTIONS_WIDTH = 150
local HELP_SIZE = 12
local HELP_HEIGHT = 72
local CURRENT = { 1, 1, 1, 0.05 }
-- The keys of the list of sections and of every setting's control.
local SECTIONS = "sections"
local CONTROL = "control"

-- The name of the section shown.
local shown: string? = nil
-- The setting whose help is shown. Without one, the section's help is.
local current: string? = nil
local rows: { { key: string, node: ui.Node } } = {}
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

-- With a star if any of its settings was changed.
local function format_section(section: settings.Section): string
    local name = string.gsub(format_name(section.name), "^%l", string.upper)
    for _, setting in section.settings do
        if setting.value ~= setting.default then
            return name .. " *"
        end
    end
    return name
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
                key = CONTROL,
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
            key = CONTROL,
            checked = setting.value,
            width = CONTROL_WIDTH,
            on_change = function(on: boolean)
                set(on, true)
            end,
        })
    end
    return ui.menu({
        key = CONTROL,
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
    return ui.row({
        key = setting.key,
        height = ROW_HEIGHT,
        gap = 8,
        ground = if setting.key == current then CURRENT else nil,
        ui.space({ width = 0 }),
        ui.text({ name, width = LABEL_WIDTH }),
        make_control(section, setting),
    })
end

local function make_help(section: settings.Section): ui.Node
    local help = section.help
    for _, setting in section.settings do
        if setting.key == current then
            help = setting.help .. (if setting.at_start then "\n(at the next start)" else "")
        end
    end
    local lines: ui.GroupProps = { gap = 2, height = HELP_HEIGHT }
    for line in string.gmatch(help, "[^\n]+") do
        table.insert(lines, ui.text({ line, size = HELP_SIZE, color = ui.theme.dim }))
    end
    return ui.column(lines)
end

local function show_section(name: string)
    shown, current = name, nil
    refresh()
end

local function make_view(): ui.Node
    local sections = settings.list()
    local names: { string }, titles: { string } = {}, {}
    for _, section in sections do
        table.insert(names, section.name)
        table.insert(titles, format_section(section))
    end
    local index = find_index(names, shown)
    local section = sections[index]
    shown = section.name
    rows = {}
    -- With the section's name as its key, each section starts at the top.
    local list: ui.ListProps = { key = section.name, height = LIST_HEIGHT }
    for _, setting in section.settings do
        local row = make_row(section.name, setting)
        table.insert(rows, { key = setting.key, node = row })
        table.insert(list, row)
    end
    return ui.row({
        gap = 12,
        ui.column({
            width = SECTIONS_WIDTH,
            fill_across = true,
            ui.picker({
                key = SECTIONS,
                choices = titles,
                selected = index,
                on_change = function(chosen: number)
                    show_section(names[chosen])
                end,
                on_enter = function()
                    if win then
                        win:focus_first(CONTROL)
                    end
                end,
            }),
            ui.space({ fill = true }),
            ui.text({ "* changed from the default", size = HELP_SIZE, color = ui.theme.dim }),
        }),
        ui.column({ gap = 10, ui.list(list), make_help(section) }),
    })
end

local function find_focused_row(): string?
    for _, row in rows do
        if ui.has_focus(row.node) then
            return row.key
        end
    end
    return nil
end

-- The setting under the mouse, or the one with the focus if that moved last.
local function find_current(): string?
    if not ui.is_pointing() then
        return find_focused_row()
    end
    for _, row in rows do
        if ui.get_state(row.node).hovered then
            return row.key
        end
    end
    return current
end

local window = ui.window({
    title = "Settings",
    modal = true,
    level = 20,
    view = make_view,
    on_close = function(w: ui.Window)
        w:close()
    end,
    -- From the settings back to the sections, and then out.
    on_back = function(w: ui.Window)
        if find_focused_row() then
            w:focus_first(SECTIONS)
        else
            w:close()
            panel.on_back()
        end
    end,
})
win = window

function panel.open()
    current = nil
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

-- Shows changes made in the settings file, and the help of another setting.
function panel.update()
    if not window:is_open() then
        return
    end
    local found = find_current()
    if settings.count_changes() ~= seen or found ~= current then
        seen, current = settings.count_changes(), found
        window:refresh()
    end
end

return panel
