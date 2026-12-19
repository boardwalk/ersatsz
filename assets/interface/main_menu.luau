-- The menu the game begins with: play alone, host a server that others
-- connect to, or connect to someone else's, which asks where it is. Who
-- plays is asked after it, by the game that is gone on to.
-- It is open while the client says the game is at its menu (the fact
-- menu), and what is chosen is asked of the game, which goes on to it or
-- says why it cannot.
--
--   local menu = require("./main_menu")
--   menu.frame(facts)              once a frame: opens it, brings it up to
--                                  date, and closes it, as the facts say

local host = require("@host")
local ui = require("./ui")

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
local shown = ""
-- Whether the game has said where a host was last joined.
local offered = false

local window: ui.Window

-- Turns to a page, which the window's title says: the game's name over
-- the choices, and over the others what is done there.
local function turn(to: string)
    page = to
    window.title = if to == "host" then "Host a server" elseif to == "join" then "Connect to a server" else "ersatsz"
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

local function join()
    host.request("join", 0, address)
end

local function choices(): { ui.Node }
    return {
        ui.button({
            "Play",
            key = "play",
            width = 220,
            on_click = function()
                host.request("play")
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
            key = "join",
            width = 220,
            on_click = function()
                go("join")
            end,
        }),
        ui.button({
            "Quit",
            key = "quit",
            width = 220,
            on_click = function()
                host.request("quit")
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
                    host.request("host", 0, where)
                end,
            }),
            back(),
        }),
    }
end

local function joining(): { ui.Node }
    if busy then
        return {
            ui.button({
                "Cancel",
                key = "cancel",
                on_click = function()
                    host.request("cancel")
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
            ui.button({ "Connect", key = "go", on_click = join }),
            back(),
        }),
    }
end

local function view(): ui.Node
    local column: ui.GroupProps = { gap = 8 }
    local rows = if page == "host" then hosting() elseif page == "join" then joining() else choices()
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

function menu.frame(facts: host.Facts)
    local given = facts.menu
    if given == nil then
        if window:is_open() then
            window:close()
        end
        shown = ""
        return
    end
    -- Not where, which the field has as it is typed.
    local now = `{given[1]}\n{given[2]}`
    if now ~= shown then
        shown = now
        told = given[1] or ""
        busy = given[2] == "1"
        -- Where a host was last joined, the first time it is said: what
        -- is typed after that is the player's.
        if not offered then
            offered = true
            address = given[3] or ""
        end
        -- Something said of connecting is said where it is asked for.
        if busy then
            turn("join")
        end
        if window:is_open() then
            window:refresh()
        end
    end
    if not window:is_open() then
        window:open()
        -- The first thing there is to choose has the focus, so that a
        -- gamepad's button chooses it at once.
        ui.event({ kind = "key_down", name = "tab", repeated = false, shift = false, ctrl = false, alt = false })
    end
end

return menu
