-- Melee attacks, for characters and baddies. A hit shape (see `find_hits`) comes
-- out in front, and the attack sends `hurt` to what it touches.

local types = require("@sim")

-- The values that this script keeps on the attacker.
export type Attacking = {
    -- The world time when the attack that it is in began.
    melee_attack_at: number?,
    -- The ids that this attack has hurt, with a space before and after each.
    melee_attack_hurt: string?,
    facing: vector?,
    -- The hit shape while it is out.
    hit_from: vector?,
    hit_to: vector?,
    hit_radius: number?,
}

export type Style = {
    -- From the start of one attack to the start of the next, in seconds.
    lasts: number,
    -- The hit shape is out between these, in seconds from the start.
    hits_from: number,
    hits_until: number,
    -- It sweeps from this angle on the right of the front to the same on the left,
    -- in radians. 0 is straight ahead.
    side: number,
    -- In metres, from the middle of the attacker, without the rounded end.
    length: number,
    radius: number,
    damage: number,
    is_target: (types.Object) -> boolean,
}

local melee_attack = {}

local EAST = vector.create(1, 0, 0)
-- In metres.
local HEIGHT = 0.8
local START = 0.3
-- The size of the ball that looks for walls. It has to be thinner than the
-- attacker, who can stand against one.
local CLEAR = 0.2

-- Moves the hit shape to its place for this far into the attack, in seconds. It stays
-- along the ground, and goes no further than the first wall.
local function move_hit_shape(self: types.Self<Attacking>, sim: types.Sim, style: Style, seconds: number)
    local feet = sim:get_place(self)
    if not feet then
        return
    end
    local done = (seconds - style.hits_from) / (style.hits_until - style.hits_from)
    local angle = (1 - 2 * done) * style.side
    local facing = self.facing or EAST
    local cos, sin = math.cos(angle), math.sin(angle)
    local way = vector.create(facing.x * cos - facing.z * sin, 0, facing.x * sin + facing.z * cos)
    local up = sim:get_ground_normal(self)
    way = vector.normalize(way - up * vector.dot(way, up))
    local middle = vector.create(0, HEIGHT, 0)
    local from = sim:add_offset(feet, middle)
    local length = sim:measure_clear(self, from, way * style.length, CLEAR)
    self.hit_from = middle + way * math.min(START, length)
    self.hit_to = middle + way * length
    self.hit_radius = style.radius
end

local function remove_hit_shape(self: types.Self<Attacking>)
    if self.hit_radius then
        self.hit_from = nil
        self.hit_to = nil
        self.hit_radius = nil
    end
end

-- Hurts whatever the hit shape touches, once in each attack.
local function send_hurt_to_touched(self: types.Self<Attacking>, sim: types.Sim, style: Style)
    for _, other in sim:find_hits(self) do
        local name = `{other} `
        local hurt = self.melee_attack_hurt or " "
        if style.is_target(other) and not string.find(hurt, " " .. name, 1, true) then
            sim:send(other, "hurt", { damage = style.damage, attacker = self })
            self.melee_attack_hurt = hurt .. name
        end
    end
end

-- Ends the attack, if there is one.
function melee_attack.stop(self: types.Self<Attacking>)
    if self.melee_attack_at then
        self.melee_attack_at = nil
        self.melee_attack_hurt = nil
        remove_hit_shape(self)
    end
end

-- Goes on with an attack, or starts one if `wanted`. Call it every turn, after
-- moving, because the hit shape starts from the new place.
function melee_attack.step(self: types.Self<Attacking>, sim: types.Sim, style: Style, wanted: boolean)
    if not self.melee_attack_at then
        if wanted then
            self.melee_attack_at = sim:get_world_time()
        end
        return
    end
    send_hurt_to_touched(self, sim, style)
    local seconds = sim:get_seconds_since(self.melee_attack_at)
    if seconds >= style.lasts then
        melee_attack.stop(self)
    elseif seconds >= style.hits_from and seconds <= style.hits_until then
        move_hit_shape(self, sim, style, seconds)
    else
        remove_hit_shape(self)
    end
end

return melee_attack
