-- The menu the game begins with: play alone, play and let others join, or
-- join someone else's game, which asks where it is and who the player is.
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

-- Which of its pages is shown: the choices, or what hosting or joining
-- asks for first.
local page = "choices"
-- What the game has to say of what was last asked, and whether it is busy
-- with it; and what the fields hold.
local told = ""
local busy = false
local where = "24642"
local address = ""
local name = ""
local password = ""
local shown = ""
-- Whether the game has said where and as whom a host was last joined; and
-- whether it has the password for where and whom the fields say now, kept
-- from the last time.
local offered = false
local saved = false

local window: ui.Window

local function go(to: string)
    page = to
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
    host.request("join_at", 0, address)
    host.request("join_as", 0, name)
    host.request("join_with", 0, password)
    host.request("join")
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
            "Host a game",
            key = "host",
            width = 220,
            on_click = function()
                go("host")
            end,
        }),
        ui.button({
            "Join a game",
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
                    -- For the game to say whether a password is kept.
                    host.request("join_at", 0, address)
                end,
            })
        ),
        asked(
            "Name",
            ui.field({
                key = "name",
                text = name,
                on_edit = function(text: string)
                    name = text
                    host.request("join_as", 0, name)
                end,
            })
        ),
        asked(
            "Password",
            ui.field({
                key = "password",
                text = password,
                secret = true,
                hint = if saved then "saved" else nil,
                on_edit = function(text: string)
                    password = text
                end,
            })
        ),
        ui.row({
            gap = 8,
            ui.button({ "Join", key = "go", on_click = join }),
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
    -- Not where and as whom, which the fields have as they are typed.
    local now = `{given[1]}\n{given[2]}\n{given[5]}`
    if now ~= shown then
        shown = now
        told = given[1] or ""
        busy = given[2] == "1"
        saved = given[5] == "1"
        -- Where and as whom a host was last joined, the first time it is
        -- said: what is typed after that is the player's.
        if not offered then
            offered = true
            address = given[3] or ""
            name = given[4] or ""
        end
        -- Something said of joining is said where joining is asked for.
        if busy then
            page = "join"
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
