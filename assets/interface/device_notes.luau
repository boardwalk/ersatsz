-- Tells a player who has no device, as when their gamepad has gone, how to go on. It is at
-- the bottom of their part of the window.

local host = require("@host")
local ui = require("@game/interface/ui")

local device_notes = {}

local WIDTH = 300
local HEIGHT = 22
local FROM_BOTTOM = 24
local GROUND = { 0.05, 0.06, 0.08, 0.72 }

-- By the player's place in the list.
local notes: { ui.Window } = {}

local function add_note(): ui.Window
    return ui.window({
        x = 0,
        y = 0,
        input = false,
        pad = 0,
        ground = GROUND,
        -- Under every other window.
        level = -1,
        view = function()
            return ui.text({ "Controller disconnected. Press any button.", width = WIDTH, height = HEIGHT, size = 13, align = "center" })
        end,
    })
end

function device_notes.update(players: { host.LocalPlayer }, width: number, height: number)
    while #notes < #players do
        table.insert(notes, add_note())
    end
    for index, note in notes do
        local player: host.LocalPlayer? = players[index]
        if player and not player.has_device then
            note:move(
                (player.left + player.width / 2) * width - WIDTH / 2,
                (player.top + player.height) * height - FROM_BOTTOM - HEIGHT
            )
            note:open()
        else
            note:close()
        end
    end
end

return device_notes
