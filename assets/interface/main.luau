-- The game's interface: the readout at the top left, the labels over objects, and the menus and
-- windows, which each have a file. host.Facts, from src/interface/facts.h, is
-- what the game tells it each frame.

local host = require("@host")
local settings = require("@settings")
local ui = require("@game/interface/ui")
local controls_panel = require("@game/interface/controls_panel")
local game_menu = require("@game/interface/game_menu")
local device_notes = require("@game/interface/device_notes")
local highlights = require("@game/interface/highlights")
local inventory_panel = require("@game/interface/inventory_panel")
local join_panel = require("@game/interface/join_panel")
local keyboard = require("@game/interface/keyboard")
local labels = require("@game/interface/labels")
local main_menu = require("@game/interface/main_menu")
local settings_panel = require("@game/interface/settings_panel")

local SIZE = 13

local facts: host.Facts = { frame = 0, seconds = 0, status = {}, players = {}, may_add_player = false, may_leave = false }

local function make_readout_lines(): { string }
    local lines: { string } = {}
    local timing = facts.timing
    if timing then
        table.insert(lines, string.format("frame %d   %.0f fps", facts.frame, timing.fps))
        table.insert(
            lines,
            string.format(
                "drawing %.1f ms: %.1f on the GPU, %.1f on the screen",
                timing.drawing_ms,
                timing.gpu_ms,
                timing.screen_ms
            )
        )
        table.insert(lines, string.format("a tick takes %.3f ms", timing.tick_ms))
    else
        table.insert(lines, string.format("frame %d", facts.frame))
    end
    for _, line in facts.status do
        table.insert(lines, line)
    end
    return lines
end

local readout = ui.window({
    anchor = "top_left",
    input = false,
    margin = 6,
    pad = 6,
    ground = { 0.05, 0.06, 0.08, 0.72 },
    view = function(): ui.Node
        local column: ui.GroupProps = { gap = 0 }
        for _, line in make_readout_lines() do
            table.insert(column, ui.text({ line, size = SIZE, color = { 0.88, 0.89, 0.86 } }))
        end
        return ui.column(column)
    end,
})

local function should_show_readout(): boolean
    for _, section in settings.list() do
        if section.name == "debug" then
            for _, setting in section.settings do
                if setting.kind == "boolean" and setting.key == "readout" then
                    return setting.value
                end
            end
        end
    end
    return false
end

-- The settings' count of changes when the readout was last updated.
local seen: number? = nil
local function update_readout()
    local changes = settings.count_changes()
    if changes == seen then
        return
    end
    seen = changes
    if should_show_readout() then
        if not readout:is_open() then
            readout:open()
        end
    elseif readout:is_open() then
        readout:close()
    end
end

-- The main menu comes back by itself.
local function make_back_handler(key: string): () -> ()
    return function()
        if facts.menu == nil then
            game_menu.open(key)
        end
    end
end
controls_panel.on_back = make_back_handler("controls")
settings_panel.on_back = make_back_handler("settings")

-- Closes whatever the menu opened, if anything.
local function toggle_menu()
    if controls_panel.close() or settings_panel.close() then
        return
    end
    if facts.menu == nil then
        game_menu.toggle()
    end
end

local entry: host.Entry = {
    frame = function(given: host.Facts, width: number, height: number)
        facts = given
        update_readout()
        readout:refresh()
        device_notes.update(given.players, width, height)
        settings_panel.update()
        controls_panel.update(given.controls)
        local away = settings_panel.is_open() or controls_panel.is_open()
        game_menu.update(given, away)
        inventory_panel.update(given)
        join_panel.update(given.joining)
        main_menu.update(given.menu, away)
        keyboard.update()
        highlights.update(given.players)
        labels.draw(given.players, given.seconds, width, height)
        ui.draw(width, height)
    end,
    event = function(e: host.Event): boolean
        if e.kind == "key_down" and not e.repeated then
            if e.name == "f1" then
                toggle_menu()
                return true
            end
        elseif e.kind == "action" and e.name == "toggle_menu" then
            toggle_menu()
            return true
        elseif e.kind == "action" and e.name == "toggle_inventory" then
            return inventory_panel.toggle(e.character)
        end
        return keyboard.handle_event(e) or ui.handle_event(e)
    end,
}

return entry
