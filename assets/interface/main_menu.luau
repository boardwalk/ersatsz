-- The menu the game begins with: play alone, host a server that others
-- connect to, or connect to someone else's, which asks where it is; the
-- controls and the settings, as the menu of a game has them; or quit. Who
-- plays is asked after it, by the game that is gone on to.
-- It is open while the client says the game is at its menu (the fact
-- menu), and what is chosen is asked of the game, which goes on to it or
-- says why it cannot.
--
--   local menu = require("./main_menu")
--   menu.frame(facts.menu, away)   once a frame: opens it, brings it up to
--                                  date, and closes it, as the fact says;
--                                  and hides it while something chosen from
--                                  it is shown (`away`)

local host = require("@host")
local ui = require("./ui")
local controls_panel = require("./controls_panel")
local settings_panel = require("./settings_panel")

local menu = {}

-- Which of its pages is shown: the choices, or what hosting or connecting
-- asks for first.
local page = "choices"
-- What the game has to say of what was last asked, and whether it is busy
-- with it; and what the fields hold.
local told = ""
local busy = false
local where = "24642"
local address = ""
local shown: host.Menu? = nil
-- Whether the game has said where a host was last joined.
local offered = false
-- The choice that hid the menu, to be in focus when it is back.
local chosen: string? = nil

local window: ui.Window

-- Turns to a page, which the window's title says: the game's name over
-- the choices, and over the others what is done there.
local function turn(to: string)
    page = to
    window.title = if to == "host" then "Host a server" elseif to == "connect" then "Connect to a server" else "ersatsz"
end

local function go(to: string)
    turn(to)
    told = ""
    window:refresh()
end

local function back(): ui.Node
    return ui.button({
        "Back",
        key = "back",
        on_click = function()
            go("choices")
        end,
    })
end

-- A line of words before a field.
local function asked(words: string, field: ui.Node): ui.Node
    return ui.row({ gap = 8, ui.text({ words, width = 90, color = ui.theme.dim }), field })
end

local function connect()
    host.request({ what = "connect", address = address })
end

local function choices(): { ui.Node }
    return {
        ui.button({
            "Play",
            key = "play",
            width = 220,
            on_click = function()
                host.request({ what = "play" })
            end,
        }),
        ui.button({
            "Host a server",
            key = "host",
            width = 220,
            on_click = function()
                go("host")
            end,
        }),
        ui.button({
            "Connect to a server",
            key = "connect",
            width = 220,
            on_click = function()
                go("connect")
            end,
        }),
        ui.button({
            "Controls",
            key = "controls",
            width = 220,
            on_click = function()
                chosen = "controls"
                controls_panel.open()
            end,
        }),
        ui.button({
            "Settings",
            key = "settings",
            width = 220,
            on_click = function()
                chosen = "settings"
                settings_panel.open()
            end,
        }),
        ui.button({
            "Quit",
            key = "quit",
            width = 220,
            on_click = function()
                host.request({ what = "quit" })
            end,
        }),
    }
end

local function hosting(): { ui.Node }
    return {
        asked(
            "Address",
            ui.field({
                key = "where",
                text = where,
                on_edit = function(text: string)
                    where = text
                end,
            })
        ),
        ui.row({
            gap = 8,
            ui.button({
                "Host",
                key = "go",
                on_click = function()
                    host.request({ what = "host", address = where })
                end,
            }),
            back(),
        }),
    }
end

local function connecting(): { ui.Node }
    if busy then
        return {
            ui.button({
                "Cancel",
                key = "cancel",
                on_click = function()
                    host.request({ what = "cancel" })
                end,
            }),
        }
    end
    return {
        asked(
            "Address",
            ui.field({
                key = "address",
                text = address,
                on_edit = function(text: string)
                    address = text
                end,
            })
        ),
        ui.row({
            gap = 8,
            ui.button({ "Connect", key = "go", on_click = connect }),
            back(),
        }),
    }
end

local function view(): ui.Node
    local column: ui.GroupProps = { gap = 8 }
    local rows = if page == "host" then hosting() elseif page == "connect" then connecting() else choices()
    for _, row in rows do
        table.insert(column, row)
    end
    if told ~= "" then
        table.insert(column, ui.text({ told, color = if busy then ui.theme.dim else { 0.95, 0.7, 0.4 } }))
    end
    return ui.column(column)
end

window = ui.window({
    title = "ersatsz",
    modal = true,
    level = 20,
    view = view,
    on_back = function()
        if page ~= "choices" and not busy then
            go("choices")
        end
    end,
})

function menu.frame(given: host.Menu?, away: boolean)
    if given == nil then
        if window:is_open() then
            window:close()
        end
        shown = nil
        return
    end
    -- Not where, which the field has as it is typed.
    if shown == nil or given.told ~= shown.told or given.busy ~= shown.busy then
        shown = given
        told = given.told
        busy = given.busy
        -- Where a server was last connected to, the first time it is said:
        -- what is typed after that is the player's.
        if not offered then
            offered = true
            address = given.address
        end
        -- Something said of connecting is said where it is asked for.
        if busy then
            turn("connect")
        end
        if window:is_open() then
            window:refresh()
        end
    end
    if away then
        window:close()
    elseif not window:is_open() then
        window:open()
        window:focus_first(chosen)
        chosen = nil
    end
end

return menu
