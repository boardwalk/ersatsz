-- The menu of a game being played, which F1 or whatever is bound to
-- show_menu opens and closes: back to the game, another player when there is
-- room for one, the controls, the settings, the menu the game begins with if
-- it began there, and to quit. The game goes on behind it.
--
--   local menu = require("./game_menu")
--   menu.toggle()                      opens it, or closes it
--   menu.open(key)                     opens it with a choice in focus: the
--                                      first, or the one with that key
--   menu.frame(facts, away)            once a frame: brings it up to date
--                                      when what may be chosen changes, and
--                                      closes it once something chosen from
--                                      it is shown (`away`)

local host = require("@host")
local ui = require("./ui")
local controls_panel = require("./controls_panel")
local settings_panel = require("./settings_panel")

local menu = {}

local WIDTH = 220

local may_add = false
local may_leave = false

local window: ui.Window

local function choice(words: string, key: string, on_click: (node: ui.Node) -> ()): ui.Node
    return ui.button({ words, key = key, width = WIDTH, on_click = on_click })
end

local function view(): ui.Node
    local column: ui.GroupProps = {
        gap = 8,
        choice("Resume", "resume", function()
            window:close()
        end),
    }
    if may_add then
        table.insert(
            column,
            choice("Add a player", "add_player", function()
                window:close()
                host.request({ what = "add_player" })
            end)
        )
    end
    table.insert(column, choice("Controls", "controls", function()
        controls_panel.open()
    end))
    table.insert(column, choice("Settings", "settings", function()
        settings_panel.open()
    end))
    if may_leave then
        table.insert(
            column,
            choice("Main menu", "main_menu", function()
                host.request({ what = "main_menu" })
            end)
        )
    end
    table.insert(
        column,
        choice("Quit", "quit", function()
            host.request({ what = "quit" })
        end)
    )
    return ui.column(column)
end

window = ui.window({
    title = "Menu",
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

function menu.frame(facts: host.Facts, away: boolean)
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
