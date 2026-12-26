-- A projectile of a ranged attack. It falls as it goes, hits the first thing in
-- its way and is gone, or goes on until its range ends.

local types = require("@sim")
local health = require("./shared/health")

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
    -- True, for the ground that it may hit.
    needs_ground: boolean,
}

-- Its size for the ground and walls, in metres. It has to be thinner than the
-- attacker, who can stand against a wall.
local CLEAR = 0.2

-- A cube, because looks cannot tilt along the way it goes.
local SIZE = vector.create(0.3, 0.3, 0.3)
local LOOK: types.Look = { { shape = "box", size = SIZE, color = vector.create(1, 0.75, 0.2) } }

local projectile: types.Kind<Projectile> = {
    step = function(self, sim)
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
        if distance or range <= 0 then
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
