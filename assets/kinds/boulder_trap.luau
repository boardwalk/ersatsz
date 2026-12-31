-- A trap on a ramp. When someone is on its lower part, a boulder drops at its top and rolls
-- down: towards whoever comes up, or after whoever goes down. It is ready again some time
-- later. It stands at the middle of the ramp's upper edge, and forward is down the ramp. Only
-- a marker shows where it is.

local types = require("@sim")
local health = require("@game/kinds/shared/health")

type Trap = {
    -- The ramp's length along the ground, its height and its width, in metres.
    ramp: vector,
    -- The world time when it is ready again.
    ready_at: number?,
    -- True in a level for a bot, which cannot get out of the way. Then it does nothing.
    for_bot: boolean?,
    -- The dungeon that it belongs to, if any, and the making of that.
    dungeon: types.Object?,
    making: number?,
}
type Self = types.Self<Trap>

local WAIT = 60 -- seconds of world time
local STAYS = 12
-- The share of the ramp from which it notices someone.
local FROM = 0.45
-- It also notices them this far after the ramp, and this far above it, in metres.
local BEYOND = 1
local ABOVE = 3
-- The boulder starts here from the ramp's upper edge, at this speed down the ramp.
local START = vector.create(0.9, 3, 0)
local SPEED = 2 -- metres a second

local function is_someone_there(self: Self, sim: types.Sim): boolean
    local ramp = self.ramp
    local orientation = sim:get_orientation(self)
    for _, other in sim:find_near(self, vector.magnitude(ramp) + BEYOND + ABOVE) do
        if other.kind == "character" and not other.flying and not health.is_dead(other) then
            local at = sim:rotate_back(orientation, sim:get_offset(self, other))
            local ground = -math.min(at.x / ramp.x, 1) * ramp.y
            if
                at.x > ramp.x * FROM
                and at.x < ramp.x + BEYOND
                and math.abs(at.z) < ramp.z / 2
                and math.abs(at.y - ground) < ABOVE
            then
                return true
            end
        end
    end
    return false
end

local trap: types.Kind<Trap> = {
    step = function(self, sim)
        local now = sim:get_world_time()
        local position = sim:get_position(self)
        if self.for_bot or not position or self.ready_at and now < self.ready_at then
            return
        end
        if is_someone_there(self, sim) then
            self.ready_at = now + WAIT
            local orientation = sim:get_orientation(self)
            sim:make("boulder", sim:add_offset(position, sim:rotate(orientation, START)), {
                decays_at = now + STAYS,
                dungeon = self.dungeon,
                making = self.making,
            }, orientation, self.forward * SPEED)
        end
    end,
}

return trap
