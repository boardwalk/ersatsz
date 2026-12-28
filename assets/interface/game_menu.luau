-- The menu of a game being played, opened and closed with F1 or the button
-- bound to toggle_menu. The game goes on behind it.

local host = require("@host")
local ui = require("@game/interface/ui")
local controls_panel = require("@game/interface/controls_panel")
local settings_panel = require("@game/interface/settings_panel")

local menu = {}

local WIDTH = 220

local may_add = false
local may_leave = false

local window: ui.Window

local function make_choice(words: string, key: string, on_click: (node: ui.Node) -> ()): ui.Node
    return ui.button({ words, key = key, width = WIDTH, on_click = on_click })
end

local function make_view(): ui.Node
    local column: ui.GroupProps = {
        gap = 8,
        make_choice("Resume", "resume", function()
            window:close()
        end),
    }
    if may_add then
        table.insert(
            column,
            make_choice("Add a player", "add_player", function()
                window:close()
                host.request({ what = "add_player" })
            end)
        )
    end
    table.insert(column, make_choice("Controls", "controls", function()
        controls_panel.open()
    end))
    table.insert(column, make_choice("Settings", "settings", function()
        settings_panel.open()
    end))
    if may_leave then
        table.insert(
            column,
            make_choice("Main menu", "main_menu", function()
                host.request({ what = "leave_game" })
            end)
        )
    end
    table.insert(
        column,
        make_choice("Quit", "quit", function()
            host.request({ what = "quit" })
        end)
    )
    return ui.column(column)
end

window = ui.window({
    title = "Menu",
    modal = true,
    level = 20,
    view = make_view,
    on_close = function(w: ui.Window)
        w:close()
    end,
    on_back = function(w: ui.Window)
        w:close()
    end,
})

-- The choice with the key gets the focus, or else the first.
function menu.open(key: string?)
    window:open()
    window:focus_first(key)
end

function menu.toggle()
    if window:is_open() then
        window:close()
    else
        menu.open()
    end
end

-- Closes the menu once a window opened from it shows (`away`).
function menu.update(facts: host.Facts, away: boolean)
    local changed = facts.may_add_player ~= may_add or facts.may_leave ~= may_leave
    may_add, may_leave = facts.may_add_player, facts.may_leave
    if not window:is_open() then
        return
    end
    if away then
        window:close()
    elseif changed then
        window:refresh()
    end
end

return menu
