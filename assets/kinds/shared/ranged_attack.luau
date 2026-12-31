-- Attacks that send a projectile where the camera looks, for characters. It
-- takes a moment to leave, and the next attack has to wait for longer.

local types = require("@sim")

-- The values that this script keeps on the attacker.
export type Attacking = {
    -- The world time when the attack began, until the next one may start.
    ranged_attack_at: number?,
    -- True once its projectile has left.
    ranged_attack_left: boolean?,
}

export type Style = {
    -- From the start of one attack to the start of the next, in seconds.
    lasts: number,
    -- The projectile leaves this long after the start, in seconds.
    leaves_after: number,
    -- The camera looks down on the character, so projectiles go up from its
    -- direction by this much, in radians.
    lift: number,
    -- See `projectile` for these.
    speed: number,
    gravity: number,
    range: number,
    radius: number,
    damage: number,
    knock: number,
}

local ranged_attack = {}

-- Above the feet, in metres. A projectile starts inside the attacker, so that
-- one who stands against a wall cannot attack through it.
local HEIGHT = 1.2

-- Returns true from the start of an attack until its projectile leaves.
function ranged_attack.is_preparing(self: types.Self<Attacking>): boolean
    return self.ranged_attack_at ~= nil and not self.ranged_attack_left
end

-- Ends the attack, if there is one.
function ranged_attack.stop(self: types.Self<Attacking>)
    if self.ranged_attack_at then
        self.ranged_attack_at = nil
        self.ranged_attack_left = nil
    end
end

local function make_projectile(self: types.Self<Attacking>, sim: types.Sim, style: Style, way: vector, up: number)
    local feet = sim:get_position(self)
    if feet then
        local motion = (way * math.cos(up) + vector.create(0, math.sin(up), 0)) * style.speed
        sim:make("projectile", sim:add_offset(feet, vector.create(0, HEIGHT, 0)), {
            motion = motion,
            gravity = style.gravity,
            range = style.range,
            radius = style.radius,
            damage = style.damage,
            knock = style.knock,
            attacker = self,
            needs_ground = true,
        }, sim:make_orientation_along(motion))
    end
end

-- Goes on with an attack, or starts one if `wanted`. The yaw and pitch are the camera's,
-- in radians. Call it every turn, after moving, because it turns the attacker.
function ranged_attack.step(
    self: types.Self<Attacking>,
    sim: types.Sim,
    style: Style,
    wanted: boolean,
    yaw: number,
    pitch: number
)
    local began_at = self.ranged_attack_at or if wanted then sim:get_world_time() else nil
    if not began_at then
        return
    end
    if self.ranged_attack_at ~= began_at then
        self.ranged_attack_at = began_at
    end
    local seconds = sim:get_seconds_since(began_at)
    if seconds >= style.lasts then
        ranged_attack.stop(self)
        return
    end
    if self.ranged_attack_left then
        return
    end
    local way = vector.create(-math.sin(yaw), 0, -math.cos(yaw))
    sim:set_orientation(self, sim:make_orientation_along(way))
    if seconds >= style.leaves_after then
        self.ranged_attack_left = true
        make_projectile(self, sim, style, way, style.lift - pitch)
    end
end

return ranged_attack
