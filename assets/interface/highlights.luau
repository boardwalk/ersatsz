-- Brightens the object that the player's character would use.

local host = require("@host")

local highlights = {}

local BRIGHT: host.Style = { tint = { 1, 1, 1, 0.55 } }

function highlights.update()
    local usable: host.Object? = host.get_character().usable
    if usable then
        host.add_style(usable, BRIGHT)
    end
end

return highlights
