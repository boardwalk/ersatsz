-- A projectile of a ranged attack. It falls as it goes, until it hits the first thing
-- in its way or its range ends. In the ground or a wall it stays for a while, so that
-- its attacker sees where it went.

local types = require("@sim")
local health = require("@game/kinds/shared/health")

type Projectile = {
    -- Its speed and direction, in metres a second.
    motion: vector,
    -- Metres a second squared.
    gravity: number,
    -- Metres that it can still go, along its way.
    range: number,
    -- Its size for whatever has a body, in metres.
    radius: number,
    damage: number,
    -- Whoever sent it, which it never hits.
    attacker: types.Object?,
    -- True while it flies, for the ground that it may hit.
    needs_ground: boolean,
    -- Ticks until it is gone, once it is stuck in the ground or a wall.
    stuck_left: number?,
}

-- Its size for the ground and walls, in metres. It has to be thinner than the
-- attacker, who can stand against a wall.
local CLEAR = 0.2

local STUCK_TICKS = 180 -- 3 seconds
-- It goes this far into the ground or a wall, in metres.
local DEPTH = 0.1

-- A cube, because looks cannot tilt along the way it goes.
local SIZE = vector.create(0.3, 0.3, 0.3)
local LOOK: types.Look = { { shape = "box", size = SIZE, color = vector.create(1, 0.75, 0.2) } }

local projectile: types.Kind<Projectile> = {
    step = function(self, sim)
        if self.stuck_left then
            self.stuck_left -= 1
            if self.stuck_left <= 0 then
                sim:destroy(self)
            end
            return
        end
        local place = sim:get_place(self)
        if not place or not sim:has_ground(self) then
            return
        end
        local before = self.motion
        local after = before - vector.create(0, self.gravity * sim.tick_seconds, 0)
        local offset = (before + after) * (sim.tick_seconds / 2)
        local range = self.range - vector.magnitude(offset)
        local distance, other = sim:find_path_hit(self, place, offset, CLEAR, self.radius, self.attacker)
        if other and health.is_enemy(other) then
            sim:send(other, "hurt", { damage = self.damage, attacker = self.attacker })
        end
        if distance and not other then
            local way = vector.normalize(offset)
            sim:give(self, sim:add_offset(place, way * (distance + DEPTH)))
            self.stuck_left = STUCK_TICKS
            self.needs_ground = false
            return
        end
        if other or range <= 0 then
            sim:destroy(self)
            return
        end
        self.motion = after
        self.range = range
        sim:give(self, sim:add_offset(place, offset))
    end,
    get_look = function()
        return LOOK
    end,
}

return projectile
