-- A treasure chest. The first character to use it gets its coins, and it fills up
-- again some time later.

local types = require("@sim")
local bodies = require("@game/kinds/shared/bodies")
local coins = require("@game/kinds/shared/coins")

type Chest = {
    -- Its size in metres.
    size: vector,
    -- The world time when it is full again, while it is empty.
    full_at: number?,
}

local COINS = 20
local WAIT = 600 -- seconds of world time
local REACH = 1.75 -- metres

local WOOD = vector.create(0.42, 0.24, 0.11)
local GOLD = vector.create(0.95, 0.75, 0.20)
local INSIDE = vector.create(0.05, 0.03, 0.02)
-- The lid's share of the height, and how far the gold band sticks out, in metres.
local LID = 0.35
local BAND = 0.03

local chest: types.Kind<Chest> = {
    step = function(self, sim)
        if self.full_at and sim:get_world_time() >= self.full_at then
            self.full_at = nil
        end
    end,
    use = function(self, sim, who)
        if not self.full_at then
            coins.add(sim, who, COINS)
            self.full_at = sim:get_world_time() + WAIT
        end
    end,
    get_use_reach = function(self)
        return if self.full_at then nil else REACH
    end,
    get_body = function(self)
        return bodies.make_box(self.size)
    end,
    -- An empty one has no lid.
    get_look = function(self)
        local whole = self.size
        local low = whole.y * (1 - LID)
        local function make_part(size: vector, height: number, color: vector): types.Part
            return { shape = "box", size = size, middle = vector.create(whole.x / 2, height, whole.z / 2), color = color }
        end
        local body = make_part(vector.create(whole.x, low, whole.z), low / 2, WOOD)
        if self.full_at then
            return { body, make_part(vector.create(whole.x - 0.2, BAND, whole.z - 0.2), low, INSIDE) }
        end
        return {
            body,
            make_part(vector.create(whole.x, whole.y * LID, whole.z), low + whole.y * LID / 2, WOOD),
            make_part(vector.create(whole.x + BAND, 2 * BAND, whole.z + BAND), low, GOLD),
        }
    end,
}

return chest
