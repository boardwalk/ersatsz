-- A window for a player who is joining to choose who to play as: one of
-- the characters there are, or a new one. It is open while the client says
-- a player is choosing (the facts joining and characters), and what they
-- choose is asked of the game, which lets them in or tells them why not and
-- has them choose again. A character someone is playing cannot be chosen.
--
--   local join = require("./join_panel")
--   join.frame(facts)              once a frame: opens it, brings it up to
--                                  date, and closes it, as the facts say

local host = require("@host")
local ui = require("./ui")

local panel = {}

-- A character there is to play: its number, how many sites it has been
-- through, how many seconds it has been played, and whether someone is
-- playing it.
type Character = { number: number, done: number, played: number, playing: boolean }

-- What the window shows: what the player plays with, what they were told
-- of their last choice, and the characters. And the facts it was made
-- from, as one line, to tell when they change.
local device = ""
local told = ""
local characters: { Character } = {}
local shown = ""

local function played(seconds: number): string
    if seconds < 60 then
        return `{seconds} s`
    elseif seconds < 3600 then
        return `{seconds // 60} min`
    end
    return `{seconds // 3600} h {seconds % 3600 // 60} min`
end

local function view(): ui.Node
    local rows: ui.ListProps = { max_height = 200 }
    for _, character in characters do
        local about = `{character.done} {if character.done == 1 then "site" else "sites"} done, played {played(character.played)}`
        table.insert(
            rows,
            ui.button({
                if character.playing
                    then `Character {character.number}: being played`
                    else `Character {character.number}: {about}`,
                key = character.number,
                width = 300,
                disabled = character.playing,
                on_click = function()
                    host.request("join", character.number)
                end,
            })
        )
    end
    local column: ui.GroupProps = {
        gap = 8,
        ui.text({ `Choose who to play as, with {device}.`, color = ui.theme.dim }),
    }
    if told ~= "" then
        table.insert(column, ui.text({ told, color = { 0.95, 0.7, 0.4 } }))
    end
    if #characters > 0 then
        table.insert(column, ui.list(rows))
    end
    table.insert(
        column,
        ui.row({
            gap = 8,
            ui.button({
                "New character",
                key = "new",
                on_click = function()
                    host.request("join", 0)
                end,
            }),
            ui.button({
                "Not now",
                key = "out",
                on_click = function()
                    host.request("stay_out")
                end,
            }),
        })
    )
    return ui.column(column)
end

local function stay_out()
    host.request("stay_out")
end

local window = ui.window({
    title = "Join",
    modal = true,
    level = 30,
    view = view,
    on_close = stay_out,
    on_back = stay_out,
})

-- A character from its line of four numbers.
local function character_of(line: string): Character?
    local number, done, seconds, playing = string.match(line, "^(%d+) (%d+) (%d+) (%d)$")
    local n, d, s = tonumber(number), tonumber(done), tonumber(seconds)
    if n == nil or d == nil or s == nil then
        return nil
    end
    return { number = n, done = d, played = s, playing = playing == "1" }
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
    local lines = facts.characters or {}
    local now = table.concat(joining, "\n") .. "\n" .. table.concat(lines, "\n")
    if now ~= shown then
        shown = now
        device = joining[1] or ""
        told = joining[2] or ""
        characters = {}
        for _, line in lines do
            local character = character_of(line)
            if character then
                table.insert(characters, character)
            end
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

return panel
