-- Attacks that send a projectile where the camera looks, for characters. It
-- takes a moment to leave, and the next attack has to wait for longer.

local types = require("@sim")

-- The values that this script keeps on the attacker.
export type Attacking = {
    -- The tick of the attack, from 1, until the next one may start.
    ranged_attack: number?,
    facing: vector?,
}

export type Style = {
    -- From the start of one attack to the start of the next.
    ticks: number,
    -- The projectile leaves at this tick of the attack.
    leaves: number,
    -- The camera looks down on the character, so projectiles go up from its
    -- direction by this much, in radians.
    lift: number,
    -- See `projectile` for these.
    speed: number,
    gravity: number,
    range: number,
    radius: number,
    damage: number,
}

local ranged_attack = {}

-- Above the feet, in metres. A projectile starts inside the attacker, so that
-- one who stands against a wall cannot attack through it.
local HEIGHT = 1.2

-- Returns true from the start of an attack until its projectile leaves.
function ranged_attack.is_preparing(self: types.Self<Attacking>, style: Style): boolean
    return self.ranged_attack ~= nil and self.ranged_attack < style.leaves
end

-- Ends the attack, if there is one.
function ranged_attack.stop(self: types.Self<Attacking>)
    if self.ranged_attack then
        self.ranged_attack = nil
    end
end

local function make_projectile(self: types.Self<Attacking>, sim: types.Sim, style: Style, way: vector, up: number)
    local feet = sim:get_place(self)
    if feet then
        sim:make("projectile", sim:add_offset(feet, vector.create(0, HEIGHT, 0)), {
            motion = (way * math.cos(up) + vector.create(0, math.sin(up), 0)) * style.speed,
            gravity = style.gravity,
            range = style.range,
            radius = style.radius,
            damage = style.damage,
            attacker = self,
            needs_ground = true,
        })
    end
end

-- Goes on with an attack, or starts one if `wanted`. Call it every tick, after
-- moving, because the attacker faces the way the projectile goes.
function ranged_attack.step(self: types.Self<Attacking>, sim: types.Sim, style: Style, wanted: boolean)
    if not self.ranged_attack and not wanted then
        return
    end
    local tick = (self.ranged_attack or 0) + 1
    if tick > style.ticks then
        ranged_attack.stop(self)
        return
    end
    self.ranged_attack = tick
    if tick > style.leaves then
        return
    end
    -- The yaw and the pitch, which is positive when it looks down, in half turns.
    local camera = sim:get_control(self, "camera")
    local yaw = camera.x * math.pi
    local way = vector.create(-math.sin(yaw), 0, -math.cos(yaw))
    if self.facing ~= way then
        self.facing = way
    end
    if tick == style.leaves then
        make_projectile(self, sim, style, way, style.lift - camera.y * math.pi)
    end
end

return ranged_attack
