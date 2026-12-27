-- Large text and text effects. The "display" picture check in build.py draws
-- it, with --interface display_sample. Text from 40 pixels up is drawn from
-- finer fields: see src/text/field.h.

local host = require("@host")
local ui = require("@game/interface/ui")

local white = { 0.96, 0.96, 0.94 }
local dark = { 0.02, 0.02, 0.03 }

local sample = ui.window({
    anchor = "center",
    ground = { 0, 0, 0, 0 },
    input = false,
    view = function()
        return ui.column({
            gap = 6,
            ui.text({ "Wayfarer's Rest", size = 64, color = white, align = "center",
                shadow = { color = { 0, 0, 0, 0.55 }, x = 2, y = 3, softness = 3 } }),
            ui.row({
                gap = 24,
                ui.text({ "Outlined", size = 40, color = white, outline = { color = { 0.05, 0.05, 0.08 }, width = 2 } }),
                ui.text({ "Glowing", size = 40, color = { 1, 0.93, 0.7 }, glow = { color = { 1, 0.6, 0.15, 0.8 }, width = 5 } }),
            }),
            ui.text({ "Small text, outlined, reads over anything: 0123456789", size = 14, color = white,
                outline = { color = { 0, 0, 0, 0.9 }, width = 1 } }),
            ui.text({ "Small text with a shadow, as on a sign", size = 14, color = white,
                shadow = { color = { 0, 0, 0, 0.8 }, x = 1, y = 1 } }),
            ui.text({ "Dark text with a light glow", size = 16, color = dark,
                glow = { color = { 1, 1, 1, 0.9 }, width = 3 } }),
        })
    end,
})
sample:open()

local entry: host.Entry = {
    frame = function(_facts: host.Facts, width: number, height: number)
        ui.draw(width, height)
    end,
}

return entry
