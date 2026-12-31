-- Melee attacks, for characters and baddies. An attack tests a hit shape (see
-- `find_hits`) at positions in front, and sends `hurt` to what it touches.

local types = require("@sim")

-- The values that this script keeps on the attacker.
export type Attacking = {
    -- The world time when the attack that it is in began.
    melee_attack_at: number?,
    -- The ids that this attack has hurt, with a space before and after each.
    melee_attack_hurt: string?,
}

export type Style = {
    -- From the start of one attack to the start of the next, in seconds.
    lasts: number,
    -- The first and the last test, in seconds from the start.
    hits_from: number,
    hits_until: number,
    -- The tests go from this angle on the right of the front to the same on the left,
    -- in radians. 0 is straight ahead.
    side: number,
    -- In metres, from the middle of the attacker, without the rounded end.
    length: number,
    radius: number,
    damage: number,
    knock: number, -- in kg m/s
    is_target: (types.Object) -> boolean,
}

local melee_attack = {}

-- In metres.
local HEIGHT = 0.8
local START = 0.3
-- The size of the ball that looks for walls. It has to be thinner than the
-- attacker, who can stand against one.
local CLEAR = 0.2
-- About this many tests are made in a second of an attack. They are at the same positions
-- at every tick rate, so a long turn makes several and a short one may make none.
local TESTS_A_SECOND = 60

-- Hurts whatever the hit shape touches at an angle from the front, once in each attack. The
-- shape stays along the ground, and goes no further than the first wall.
local function send_hurt_at(self: types.Self<Attacking>, sim: types.Sim, style: Style, angle: number)
    local feet = sim:get_position(self)
    if not feet then
        return
    end
    local facing = self.forward
    local cos, sin = math.cos(angle), math.sin(angle)
    local way = vector.create(facing.x * cos - facing.z * sin, 0, facing.x * sin + facing.z * cos)
    local below = sim:cast(self, sim:add_offset(feet, vector.create(0, HEIGHT, 0)), vector.create(0, -2 * HEIGHT, 0))
    local up = if below and below.normal.y > 0.6 then below.normal else vector.create(0, 1, 0)
    way = vector.normalize(way - up * vector.dot(way, up))
    local middle = vector.create(0, HEIGHT, 0)
    local length = sim:measure_clear(self, sim:add_offset(feet, middle), way * style.length, CLEAR)
    local from = middle + way * math.min(START, length)
    for _, other in sim:find_hits(self, from, middle + way * length, style.radius) do
        local name = `{other} `
        local hurt = self.melee_attack_hurt or " "
        if style.is_target(other) and not string.find(hurt, " " .. name, 1, true) then
            sim:send(other, "hurt", { damage = style.damage, attacker = self, knock = facing * style.knock })
            self.melee_attack_hurt = hurt .. name
        end
    end
end

-- Makes the tests that have come due since the last turn.
local function make_due_tests(self: types.Self<Attacking>, sim: types.Sim, style: Style, seconds: number)
    local lasts = style.hits_until - style.hits_from
    local steps = math.max(math.round(lasts * TESTS_A_SECOND), 1)
    local function count_due(at: number): number
        local done = math.floor((at - style.hits_from) / lasts * steps + 0.001) -- for rounding
        return math.clamp(done + 1, 0, steps + 1)
    end
    for test = count_due(seconds - sim.turn_seconds) + 1, count_due(seconds) do
        send_hurt_at(self, sim, style, (1 - 2 * (test - 1) / steps) * style.side)
    end
end

-- Ends the attack, if there is one.
function melee_attack.stop(self: types.Self<Attacking>)
    if self.melee_attack_at then
        self.melee_attack_at = nil
        self.melee_attack_hurt = nil
    end
end

-- Goes on with an attack, or starts one if `wanted`. Call it every turn, after moving.
function melee_attack.step(self: types.Self<Attacking>, sim: types.Sim, style: Style, wanted: boolean)
    if not self.melee_attack_at then
        if wanted then
            self.melee_attack_at = sim:get_world_time()
        end
        return
    end
    local seconds = sim:get_seconds_since(self.melee_attack_at)
    make_due_tests(self, sim, style, seconds)
    if seconds >= style.lasts then
        melee_attack.stop(self)
    end
end

return melee_attack
