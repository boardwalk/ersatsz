-- Tells a player who has no device, as when their gamepad has gone, how to go on.

local ui = require("@game/interface/ui")

local device_note = {}

local window = ui.window({
    anchor = "bottom",
    margin = 24,
    input = false,
    pad = 0,
    ground = { 0.05, 0.06, 0.08, 0.72 },
    -- Under every other window.
    level = -1,
    view = function()
        return ui.text({ "No controller. Press any button.", width = 300, height = 22, size = 13, align = "center" })
    end,
})

function device_note.update(has_device: boolean)
    if has_device then
        window:close()
    else
        window:open()
    end
end

return device_note
