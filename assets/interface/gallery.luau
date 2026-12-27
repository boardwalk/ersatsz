-- Every widget of the toolkit in one window. The "widgets" picture check in
-- build.py draws it, with --interface gallery. It is modal, so that the first
-- widget shows its focus.

local host = require("@host")
local ui = require("@game/interface/ui")

local volume = 0.6
local shadows = true
local subtitles = false
local quality = 2
local name = "Wanderer"

local gallery = ui.window({
    title = "Widgets",
    modal = true,
    on_close = function() end,
    view = function(): ui.Node
        local rows: ui.ListProps = { gap = 0 }
        for i = 1, 12 do
            table.insert(rows, ui.text({ `Row {i} of a list that scrolls`, key = i, height = 22 }))
        end
        return ui.row({
            gap = 16,
            ui.column({
                gap = 10,
                ui.text({ "Buttons", color = ui.theme.dim }),
                ui.row({ gap = 8, ui.button({ "Play" }), ui.button({ "Settings" }), ui.button({ "Quit", disabled = true }) }),
                ui.text({ "Checkboxes", color = ui.theme.dim }),
                ui.checkbox({ "Shadows", checked = shadows }),
                ui.checkbox({ "Subtitles", checked = subtitles }),
                ui.text({ "A slider and a menu", color = ui.theme.dim }),
                ui.slider({ value = volume, width = 200 }),
                ui.menu({ choices = { "Low", "Medium", "High" }, selected = quality, width = 200 }),
                ui.text({ "A field", color = ui.theme.dim }),
                ui.field({ text = name, width = 200 }),
            }),
            ui.column({
                gap = 10,
                ui.text({ "A list", color = ui.theme.dim }),
                ui.list(rows),
                ui.text({ "Large text", size = 26 }),
                ui.text({ "Small text", size = 11, color = ui.theme.dim }),
            }),
        })
    end,
})
gallery:open()
gallery:focus_first()

local entry: host.Entry = {
    frame = function(_facts: host.Facts, width: number, height: number)
        ui.draw(width, height)
    end,
    event = function(e: host.Event): boolean
        return ui.handle_event(e)
    end,
}

return entry
