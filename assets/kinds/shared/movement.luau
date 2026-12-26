-- Walking, jumping and flying for a body. Characters and walking objects
-- share it.
-- The numbers are chosen to be forgiving, and meant to be tuned.

local types = require("@sim")

-- The values that this script keeps on the object that it moves.
export type Moving = {
    -- The way it faces along the ground, of length 1.
    facing: vector?,
    -- Ticks left in which a jump is still allowed after leaving the ground.
    late_jump: number?,
    -- Ticks left in which a press of jump still counts.
    early_jump: number?,
    -- Rising from a jump that is still held.
    jumping: boolean?,
    -- Ticks on the ground in a row, up to SAFE_TICKS.
    ticks_on_ground: number?,
    -- The place its feet go back to after falling out of the world.
    safe_place: types.Place?,
    -- The count of travels when safe_place was last set.
    safe_travels: number?,
    -- Times it was put back after a fall.
    falls: number?,
    -- Times it went through a portal or was sent elsewhere, which the
    -- simulation counts.
    travels: number?,
    -- Flying bodies go through everything.
    flying: boolean?,
}

-- The moves asked for in one tick.
export type Wish = {
    -- Along the ground: east and south, up to length 1.
    push: vector,
    -- Held, which also flies up.
    jump: boolean,
    -- First held in this tick.
    jump_pressed: boolean,
    -- Held, to fly down.
    down: boolean,
    -- Runs at SPRINT_SPEED, also through a jump.
    sprint: boolean?,
}

local movement = {}

movement.RUN_SPEED = 6 -- metres a second
local SPRINT_SPEED = 9 -- metres a second
local FLY_SPEED = 20 -- metres a second, each way
local GROUND_PICK_UP = 50 -- metres a second squared, while speeding up
local GROUND_BRAKE = 60 -- while stopping
local AIR_PICK_UP = 25
local AIR_BRAKE = 6
local JUMP_SPEED = 12 -- metres a second upwards at take-off
local RISE_GRAVITY = 28 -- metres a second squared: a full jump reaches about 2.5 m
local FALL_GRAVITY = 40
local FALL_SPEED_LIMIT = 30 -- metres a second
-- Releasing jump while rising slows the rise to this, so a tap is a hop.
local SHORT_HOP_SPEED = 4
-- A jump still works this many ticks after running off an edge.
local LATE_JUMP_TICKS = 6
-- A press this many ticks before landing jumps on landing.
local EARLY_JUMP_TICKS = 8
-- Standing this long on solid ground makes it a safe place.
local SAFE_TICKS = 20
-- Ledges up to this high are walked up without a jump: a cell and a bit.
local STEP_UP = 0.55 -- metres
-- Ground that drops by up to this in a tick is followed down, as on a ramp.
local STICK_DOWN = 0.3 -- metres

local NO_PUSH = vector.create(0, 0, 0)

-- Sets a value only if it differs, so that a body at rest changes nothing.
local function keep(self: any, name: string, value: types.Value?)
    if self[name] ~= value then
        self[name] = value
    end
end

-- Moves `from` towards `to` by at most `most`.
local function approach(from: vector, to: vector, most: number): vector
    local step = to - from
    local distance = vector.magnitude(step)
    if distance <= most then
        return to
    end
    return from + step * (most / distance)
end

-- Returns the push with a length of at most 1, and faces the way it goes.
local function take_push(self: types.Self<Moving>, push: vector): (vector, boolean)
    local ask = vector.magnitude(push)
    local asking = ask > 0.05
    if asking then
        keep(self, "facing", push / ask)
    end
    return if ask > 1 then push / ask else push, asking
end

local function fly(self: types.Self<Moving>, sim: types.Sim, wish: Wish)
    local push = take_push(self, wish.push)
    local up = (if wish.jump then 1 else 0) - (if wish.down then 1 else 0)
    local speed = vector.create(push.x, up, push.z) * FLY_SPEED
    local place = sim:get_place(self)
    if place then
        sim:set_place(self, sim:add_offset(place, speed * sim.tick_seconds))
    end
    sim:set_velocity(self, speed)
    keep(self, "jumping", nil)
    keep(self, "ticks_on_ground", 0)
    keep(self, "late_jump", 0)
    keep(self, "early_jump", 0)
end

-- Moves the body of `self` for one tick. Call it every tick, with no push to
-- stand still, or the body hangs in the air.
function movement.step(self: types.Self<Moving>, sim: types.Sim, wish: Wish)
    local place = sim:get_place(self)
    if not sim:has_body(self) or not place then
        return
    end
    if self.flying then
        fly(self, sim, wish)
        return
    end
    local seconds = sim.tick_seconds
    local grounded = sim:is_on_ground(self)
    local ticks_on_ground = self.ticks_on_ground or 0
    local late_jump = self.late_jump or 0
    local early_jump = self.early_jump or 0
    local jumping = self.jumping == true
    -- The place where it arrives is the new safe place.
    local safe_place: types.Place = self.safe_place or place
    if not self.safe_place or self.safe_travels ~= self.travels then
        safe_place = place
        self.safe_place = place
        self.safe_travels = self.travels
    end
    -- Left the ground without jumping.
    local stepped_off = not grounded and ticks_on_ground > 0

    local push, asking = take_push(self, wish.push)
    local change = if grounded then GROUND_BRAKE else AIR_BRAKE
    if asking then
        change = if grounded then GROUND_PICK_UP else AIR_PICK_UP
    end
    local before = self.velocity
    local speed = if wish.sprint then SPRINT_SPEED else movement.RUN_SPEED
    local along = approach(vector.create(before.x, 0, before.z), push * speed, change * seconds)

    if grounded then
        ticks_on_ground = math.min(ticks_on_ground + 1, SAFE_TICKS)
        late_jump = LATE_JUMP_TICKS
    else
        ticks_on_ground = 0
        late_jump = math.max(late_jump - 1, 0)
    end
    early_jump = if wish.jump_pressed then EARLY_JUMP_TICKS else math.max(early_jump - 1, 0)
    local jump = early_jump > 0 and late_jump > 0
    if jump then
        early_jump = 0
        late_jump = 0
        ticks_on_ground = 0
        jumping = true
    end

    -- Walking also presses straight into the ground, which stops the body
    -- from sliding down slopes.
    local walking = grounded and not jump
    local velocity: vector
    local move: vector
    if walking then
        -- Follow the slope, so that ramps are run at the same speed as flat
        -- ground.
        local normal = sim:get_ground_normal(self)
        local slope = -(normal.x * along.x + normal.z * along.z) / normal.y
        velocity = vector.create(along.x, slope, along.z)
        move = velocity - normal * (FALL_GRAVITY * seconds)
        jumping = false
    else
        -- Only jumps go up, so running off the top of a ramp does not launch
        -- the body.
        local rise = before.y
        if jump then
            rise = JUMP_SPEED
        elseif jumping and not wish.jump then
            rise = math.min(rise, SHORT_HOP_SPEED)
            jumping = false
        elseif stepped_off then
            rise = math.min(rise, 0)
        end
        if rise <= 0 then
            jumping = false
        end
        local gravity = if rise > 0 then RISE_GRAVITY else FALL_GRAVITY
        velocity =
            vector.create(along.x, math.max(rise - gravity * seconds, -FALL_SPEED_LIMIT), along.z)
        move = velocity
    end

    sim:move(self, move, if velocity.y > 0 then RISE_GRAVITY else FALL_GRAVITY, STEP_UP)
    -- Stay on ramps that lead down.
    if walking and not sim:is_on_ground(self) then
        sim:stick_to_ground(self, STICK_DOWN)
    end
    local now = sim:get_place(self) or place
    -- The velocity does not change by itself when something overhead stops a
    -- jump.
    if
        not walking
        and velocity.y > 1
        and sim:get_place_offset(place, now).y < 0.25 * velocity.y * seconds
    then
        velocity = vector.create(velocity.x, 0, velocity.z)
        jumping = false
    end
    sim:set_velocity(self, velocity)

    if sim:has_fallen(self) then
        sim:set_place(self, safe_place)
        sim:set_velocity(self, NO_PUSH)
        self.falls = (self.falls or 0) + 1
        ticks_on_ground = 0
        late_jump = 0
        early_jump = 0
        jumping = false
    elseif
        ticks_on_ground >= SAFE_TICKS
        and vector.magnitude(sim:get_place_offset(safe_place, now)) > 0
        and sim:find_ground(self, sim:add_offset(now, vector.create(0, 0.25, 0)), 0.75)
    then
        self.safe_place = now
    end
    keep(self, "ticks_on_ground", ticks_on_ground)
    keep(self, "late_jump", late_jump)
    keep(self, "early_jump", early_jump)
    keep(self, "jumping", if jumping then true else nil)
end

return movement
