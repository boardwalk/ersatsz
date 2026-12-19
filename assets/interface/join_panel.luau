-- A window for a player who is joining a world that is kept: they say who
-- they are, by choosing an account that is remembered on this machine or
-- by its name and password, and then choose which of that account's
-- characters to play, or name a new one. It is open while the client says
-- a player is choosing (the facts joining, accounts and characters), and
-- what they choose is asked of the game, which goes on or tells them why
-- not.
--
--   local join = require("./join_panel")
--   join.frame(facts)              once a frame: opens it, brings it up to
--                                  date, and closes it, as the facts say

local host = require("@host")
local ui = require("./ui")

local panel = {}

-- A character there is to play: its number and its name, how many sites it
-- has been through, how many seconds it has been played, and whether
-- someone is playing it.
type Character = { number: number, name: string, done: number, played: number, playing: boolean }

-- What the window shows, as the game said it: what the player plays with,
-- or nothing if they are the first and have yet to touch anything; what
-- they were told of what they last asked; the page they are at; whether
-- the game is busy with what they asked; the account they are; the
-- accounts remembered here; and their account's characters. And the facts
-- it was made from, as one line, to tell when they change.
local device = ""
local told = ""
local page = ""
local busy = false
local account = ""
local accounts: { string } = {}
local characters: { Character } = {}
local shown = ""
-- What the fields hold, and whether the player is to be remembered here.
local name = ""
local password = ""
local remember = false
local called = ""

local function played(seconds: number): string
    if seconds < 60 then
        return `{seconds} s`
    elseif seconds < 3600 then
        return `{seconds // 60} min`
    end
    return `{seconds // 3600} h {seconds % 3600 // 60} min`
end

local function stay_out()
    host.request("stay_out")
end

local function back(): ui.Node
    return ui.button({
        "Back",
        key = "back",
        disabled = busy,
        on_click = function()
            host.request("back")
        end,
    })
end

-- A line of words before a field.
local function asked(words: string, field: ui.Node): ui.Node
    return ui.row({ gap = 8, ui.text({ words, width = 90, color = ui.theme.dim }), field })
end

local function log_in()
    host.request("login_as", 0, name)
    host.request("login_with", 0, password)
    host.request("login", if remember then 1 else 0)
    password = ""
end

local function create()
    host.request("join_new", 0, called)
end

-- The accounts remembered on this machine, to choose one of.
local function accounts_page(): { ui.Node }
    local rows: ui.ListProps = { max_height = 200 }
    for _, each in accounts do
        table.insert(
            rows,
            ui.button({
                each,
                key = each,
                width = 300,
                disabled = busy,
                on_click = function()
                    host.request("login_saved", 0, each)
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
                disabled = busy,
                on_click = function()
                    host.request("login_page")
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
                disabled = busy,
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
                disabled = busy,
                on_edit = function(text: string)
                    password = text
                end,
            })
        ),
        ui.checkbox({
            "Remember me",
            key = "remember",
            checked = remember,
            disabled = busy,
            on_change = function(checked: boolean)
                remember = checked
            end,
        }),
        ui.row({
            gap = 8,
            ui.button({ "Log in", key = "go", disabled = busy, on_click = log_in }),
            back(),
        }),
    }
end

-- The account's characters, to choose one of.
local function characters_page(): { ui.Node }
    local rows: ui.ListProps = { max_height = 200 }
    for _, character in characters do
        local about = `{character.done} {if character.done == 1 then "site" else "sites"} done, played {played(character.played)}`
        table.insert(
            rows,
            ui.button({
                if character.playing then `{character.name}: being played` else `{character.name}: {about}`,
                key = character.number,
                width = 300,
                disabled = busy or character.playing,
                on_click = function()
                    host.request("join", character.number)
                end,
            })
        )
    end
    local nodes: { ui.Node } = {}
    if #characters > 0 then
        table.insert(nodes, ui.list(rows))
    end
    table.insert(
        nodes,
        ui.row({
            gap = 8,
            ui.button({
                "New character",
                key = "new",
                disabled = busy,
                on_click = function()
                    host.request("name_page")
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
                disabled = busy,
                on_edit = function(text: string)
                    called = text
                end,
            })
        ),
        ui.row({
            gap = 8,
            ui.button({ "Create", key = "go", disabled = busy, on_click = create }),
            back(),
        }),
    }
end

-- What the window's title says, which is what is done at its page.
local function title(): string
    if page == "characters" then
        return `{account}'s characters`
    elseif page == "name" then
        return "New character"
    elseif page == "accounts" then
        return "Choose an account"
    end
    return "Log in"
end

local function view(): ui.Node
    local column: ui.GroupProps = { gap = 8 }
    -- What a player who is dropping in plays with, which says whose
    -- window this is.
    if device ~= "" and (page == "accounts" or page == "login") then
        table.insert(column, ui.text({ `Log in to play with {device}.`, color = ui.theme.dim }))
    end
    local rows = if page == "accounts"
        then accounts_page()
        elseif page == "characters" then characters_page()
        elseif page == "name" then name_page()
        else login_page()
    for _, row in rows do
        table.insert(column, row)
    end
    if told ~= "" then
        table.insert(column, ui.text({ told, color = { 0.95, 0.7, 0.4 } }))
    end
    return ui.column(column)
end

local window = ui.window({
    title = "Log in",
    modal = true,
    level = 30,
    view = view,
    on_close = stay_out,
    on_back = function()
        if not busy then
            host.request("back")
        end
    end,
})

-- A character from its line of four numbers and a name.
local function character_of(line: string): Character?
    local number, done, seconds, playing, called_as = string.match(line, "^(%d+) (%d+) (%d+) (%d) (.*)$")
    local n, d, s = tonumber(number), tonumber(done), tonumber(seconds)
    if n == nil or d == nil or s == nil then
        return nil
    end
    return { number = n, name = called_as or "", done = d, played = s, playing = playing == "1" }
end

-- Gives the first thing there is to choose the focus, so that a gamepad's
-- button chooses it at once.
local function focus_first()
    ui.event({ kind = "key_down", name = "tab", repeated = false, shift = false, ctrl = false, alt = false })
end

function panel.frame(facts: host.Facts)
    local joining = facts.joining
    if joining == nil then
        if window:is_open() then
            window:close()
        end
        shown = ""
        return
    end
    local names = facts.accounts or {}
    local lines = facts.characters or {}
    local now = table.concat(joining, "\n") .. "\n\n" .. table.concat(names, "\n") .. "\n\n" .. table.concat(lines, "\n")
    local turned = false
    if now ~= shown then
        shown = now
        device = joining[1] or ""
        told = joining[2] or ""
        turned = page ~= (joining[3] or "")
        if turned and joining[3] == "login" then
            -- The name it was last asked by, to be typed over.
            name = joining[6] or ""
            password = ""
        elseif turned and joining[3] == "name" then
            called = ""
        end
        page = joining[3] or ""
        busy = joining[4] == "1"
        account = joining[5] or ""
        accounts = names
        characters = {}
        for _, line in lines do
            local character = character_of(line)
            if character then
                table.insert(characters, character)
            end
        end
        window.title = title()
        if window:is_open() then
            window:refresh()
        end
    end
    if not window:is_open() then
        name = joining[6] or ""
        password = ""
        remember = false
        called = ""
        window:open()
        focus_first()
    elseif turned then
        focus_first()
    end
end

return panel
