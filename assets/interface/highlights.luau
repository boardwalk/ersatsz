-- Brightens the object that a player's character would use, for that player only.

local host = require("@host")

local highlights = {}

local BRIGHT: host.Style = { tint = { 1, 1, 1, 0.55 } }

function highlights.update(players: { host.LocalPlayer })
    for _, player in players do
        local character = host.get_object(player.character)
        local usable: host.Object? = character.usable
        if usable then
            host.add_style(character, usable, BRIGHT)
        end
    end
end

return highlights
