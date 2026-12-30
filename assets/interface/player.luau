-- The interface of one player, in their part of the screen: labels over objects, what they
-- can use, and their inventory. Each player here runs a copy of their own, so nothing in
-- these scripts has to know of other players. The menus that all share are in main.luau, which
-- gets every event first.

local host = require("@host")
local ui = require("@game/interface/ui")
local device_note = require("@game/interface/device_note")
local highlights = require("@game/interface/highlights")
local inventory_panel = require("@game/interface/inventory_panel")
local labels = require("@game/interface/labels")

local entry: host.PlayerEntry = {
    frame = function(facts: host.PlayerFacts, width: number, height: number)
        device_note.update(facts.has_device)
        inventory_panel.update(facts.is_map_open)
        highlights.update()
        labels.draw(facts.seconds, width, height)
        ui.draw(width, height)
    end,
    event = function(e: host.Event): boolean
        if e.kind == "action" and e.name == "toggle_inventory" then
            return inventory_panel.toggle()
        end
        return ui.handle_event(e)
    end,
}

return entry
