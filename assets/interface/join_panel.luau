-- A window for a player who is joining: one who is added presses something on
-- the device they will play with; and in a world that is kept they say who
-- they are, by choosing an account that is remembered on this machine or
-- by its name and password, and then choose which of that account's
-- characters to play, or name a new one. It is open while the client says
-- a player is choosing (the fact joining), and what they choose is asked
-- of the game, which goes on or tells them why not.
--
--   local join = require("./join_panel")
--   join.frame(facts.joining)      once a frame: opens it, brings it up to
--                                  date, and closes it, as the fact says

local host = require("@host")
local ui = require("./ui")

local panel = {}

-- What the window shows, as the game last said it; and whether it has said
-- anything since the window was last closed.
local now: host.Joining = {
    device = "",
    told = "",
    page = "",
    busy = false,
    account = "",
    name = "",
    accounts = {},
    characters = {},
}
local said = false
-- What the fields hold, and whether the player is to be remembered here.
local name = ""
local password = ""
local remember = false
local called = ""

local window: ui.Window

local function played(seconds: number): string
    if seconds < 60 then
        return `{seconds} s`
    elseif seconds < 3600 then
        return `{seconds // 60} min`
    end
    return `{seconds // 3600} h {seconds % 3600 // 60} min`
end

local function stay_out()
    host.request({ what = "stay_out" })
end

local function back(): ui.Node
    return ui.button({
        "Back",
        key = "back",
        disabled = now.busy,
        on_click = function()
            host.request({ what = "back" })
        end,
    })
end

-- A line of words before a field.
local function asked(words: string, field: ui.Node): ui.Node
    return ui.row({ gap = 8, ui.text({ words, width = 90, color = ui.theme.dim }), field })
end

local function log_in()
    host.request({ what = "login", name = name, password = password, remember = remember })
    password = ""
end

local function create()
    host.request({ what = "join_new", name = called })
end

-- What the player will play with, which the game hears for itself.
local function device_page(): { ui.Node }
    return {
        ui.text({ "Press a button on the device to use." }),
        ui.button({ "Cancel", key = "cancel", on_click = stay_out }),
    }
end

-- The accounts remembered on this machine, to choose one of.
local function accounts_page(): { ui.Node }
    local rows: ui.ListProps = { max_height = 200 }
    for _, each in now.accounts do
        table.insert(
            rows,
            ui.button({
                each,
                key = each,
                width = 300,
                disabled = now.busy,
                on_click = function()
                    host.request({ what = "login_saved", name = each })
                end,
            })
        )
    end
    return {
        ui.list(rows),
        ui.row({
            gap = 8,
            ui.button({
                "Use another account",
                key = "other",
                disabled = now.busy,
                on_click = function()
                    host.request({ what = "login_page" })
                end,
            }),
            back(),
        }),
    }
end

-- An account's name and its password.
local function login_page(): { ui.Node }
    return {
        asked(
            "Name",
            ui.field({
                key = "name",
                text = name,
                disabled = now.busy,
                on_edit = function(text: string)
                    name = text
                end,
            })
        ),
        asked(
            "Password",
            ui.field({
                key = "password",
                text = password,
                secret = true,
                disabled = now.busy,
                on_edit = function(text: string)
                    password = text
                end,
            })
        ),
        ui.checkbox({
            "Remember me",
            key = "remember",
            checked = remember,
            disabled = now.busy,
            on_change = function(checked: boolean)
                remember = checked
                window:refresh()
            end,
        }),
        ui.row({
            gap = 8,
            ui.button({ "Log in", key = "go", disabled = now.busy, on_click = log_in }),
            back(),
        }),
    }
end

-- The account's characters, to choose one of.
local function characters_page(): { ui.Node }
    local rows: ui.ListProps = { max_height = 200 }
    for _, character in now.characters do
        local about = `{character.done} {if character.done == 1 then "site" else "sites"} done, played {played(character.played)}`
        table.insert(
            rows,
            ui.button({
                if character.playing then `{character.name}: being played` else `{character.name}: {about}`,
                key = character.number,
                width = 300,
                disabled = now.busy or character.playing,
                on_click = function()
                    host.request({ what = "join", character = character.number })
                end,
            })
        )
    end
    local nodes: { ui.Node } = {}
    if #now.characters > 0 then
        table.insert(nodes, ui.list(rows))
    end
    table.insert(
        nodes,
        ui.row({
            gap = 8,
            ui.button({
                "New character",
                key = "new",
                disabled = now.busy,
                on_click = function()
                    host.request({ what = "name_page" })
                end,
            }),
            back(),
        })
    )
    return nodes
end

-- What a new character is called.
local function name_page(): { ui.Node }
    return {
        asked(
            "Name",
            ui.field({
                key = "called",
                text = called,
                disabled = now.busy,
                on_edit = function(text: string)
                    called = text
                end,
            })
        ),
        ui.row({
            gap = 8,
            ui.button({ "Create", key = "go", disabled = now.busy, on_click = create }),
            back(),
        }),
    }
end

-- What the window's title says, which is what is done at its page.
local function title(): string
    if now.page == "characters" then
        return `{now.account}'s characters`
    elseif now.page == "name" then
        return "New character"
    elseif now.page == "accounts" then
        return "Choose an account"
    elseif now.page == "device" then
        return "Add a player"
    end
    return "Log in"
end

local function view(): ui.Node
    local column: ui.GroupProps = { gap = 8 }
    -- What a player who is dropping in plays with, which says whose
    -- window this is.
    if now.device ~= "" and (now.page == "accounts" or now.page == "login") then
        table.insert(column, ui.text({ `Log in to play with {now.device}.`, color = ui.theme.dim }))
    end
    local rows = if now.page == "accounts"
        then accounts_page()
        elseif now.page == "characters" then characters_page()
        elseif now.page == "name" then name_page()
        elseif now.page == "device" then device_page()
        else login_page()
    for _, row in rows do
        table.insert(column, row)
    end
    if now.told ~= "" then
        table.insert(column, ui.text({ now.told, color = { 0.95, 0.7, 0.4 } }))
    end
    return ui.column(column)
end

window = ui.window({
    title = "Log in",
    modal = true,
    level = 30,
    view = view,
    on_close = stay_out,
    on_back = function()
        if not now.busy then
            host.request({ what = "back" })
        end
    end,
})

function panel.frame(joining: host.Joining?)
    if joining == nil then
        if window:is_open() then
            window:close()
        end
        said = false
        return
    end
    local turned = false
    if not said or not ui.same(joining, now) then
        said = true
        turned = now.page ~= joining.page
        if turned and joining.page == "login" then
            -- The name it was last asked by, to be typed over.
            name = joining.name
            password = ""
        elseif turned and joining.page == "name" then
            called = ""
        end
        now = joining
        window.title = title()
        if window:is_open() then
            window:refresh()
        end
    end
    if not window:is_open() then
        name = joining.name
        password = ""
        remember = false
        called = ""
        window:open()
        window:focus_first()
    elseif turned then
        window:focus_first()
    end
end

return panel
