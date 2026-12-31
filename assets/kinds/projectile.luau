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
    -- Its size for whoever it can hurt, in metres.
    radius: number,
    damage: number,
    knock: number, -- in kg m/s
    -- Whoever sent it, which it never hits.
    attacker: types.Object?,
    -- True while it flies, for the ground that it may hit, and false once it is stuck in
    -- the ground or a wall.
    needs_ground: boolean,
}

-- Its size for the ground and walls, in metres. It has to be thinner than the
-- attacker, who can stand against a wall.
local CLEAR = 0.2

local STAYS = 3 -- seconds after it last moved
-- It goes this far into the ground or a wall, in metres.
local DEPTH = 0.1

-- Long, because it points along the way it goes.
local SIZE = vector.create(0.6, 0.15, 0.15)
local LOOK: types.Look = { { shape = "box", size = SIZE, color = vector.create(1, 0.75, 0.2) } }

local projectile: types.Kind<Projectile> = {
    step = function(self, sim)
        local position = sim:get_position(self)
        if not self.needs_ground or not position or not sim:has_ground(self) then
            return
        end
        local before = self.motion
        local after = before - vector.create(0, self.gravity * sim.turn_seconds, 0)
        local offset = (before + after) * (sim.turn_seconds / 2)
        local range = self.range - vector.magnitude(offset)
        local distance, other = sim:find_path_hit(self, position, offset, CLEAR, self.radius, self.attacker)
        -- Doors and chests have bodies too, but no health.
        local is_alive = other ~= nil and other.health ~= nil
        if other and is_alive and health.is_enemy(other) then
            sim:send(other, "hurt", {
                damage = self.damage,
                attacker = self.attacker,
                knock = vector.normalize(offset) * self.knock,
            })
        end
        if distance and not is_alive then
            local way = vector.normalize(offset)
            sim:give(self, sim:add_offset(position, way * (distance + DEPTH)))
            self.needs_ground = false
            return
        end
        if is_alive or range <= 0 then
            sim:destroy(self)
            return
        end
        self.motion = after
        sim:set_orientation(self, sim:make_orientation_along(after))
        self.range = range
        sim:give(self, sim:add_offset(position, offset))
    end,
    get_decay_time = function()
        return STAYS
    end,
    get_look = function()
        return LOOK
    end,
}

return projectile
