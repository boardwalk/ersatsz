-- Walking, jumping and flying for a body. Characters and walking objects
-- share it.
-- The numbers are chosen to be forgiving, and meant to be tuned.

local types = require("@sim")

-- The values that this script keeps on the object that it moves.
export type Moving = {
    -- The way it faces along the ground, of length 1.
    facing: vector?,
    -- The world times when it last came to the ground and ran off it. Each is only set
    -- while that is where it is, and a jump clears both.
    landed_at: number?,
    left_ground_at: number?,
    -- The world time of the last press of jump that has not made it jump.
    jump_pressed_at: number?,
    -- Rising from a jump that is still held.
    jumping: boolean?,
    -- The position its feet go back to after falling out of the world.
    safe_position: types.Position?,
    -- The count of travels when safe_position was last set.
    safe_travels: number?,
    -- Times it was put back after a fall.
    falls: number?,
    -- Times it went through a portal or was sent elsewhere, which the
    -- simulation counts.
    travels: number?,
    -- Flying bodies go through everything.
    flying: boolean?,
}

-- The moves asked for in one turn.
export type Wish = {
    -- Along the ground: east and south, up to length 1.
    push: vector,
    -- Held, which also flies up.
    jump: boolean,
    -- First held in this turn.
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
local JUMP_SPEED = 11.77 -- metres a second upwards at take-off
local RISE_GRAVITY = 28 -- metres a second squared: a full jump reaches about 2.5 m
local FALL_GRAVITY = 40
local FALL_SPEED_LIMIT = 30 -- metres a second
-- Releasing jump while rising slows the rise to this, so a tap is a hop.
local SHORT_HOP_SPEED = 3.77
-- A jump still works for this long after running off an edge.
local LATE_JUMP = 0.08 -- seconds
-- A press this long before landing jumps on landing.
local EARLY_JUMP = 0.13 -- seconds
-- Standing this long on solid ground makes it a safe position.
local SAFE_AFTER = 0.31 -- seconds
-- Ledges up to this high are walked up without a jump: a cell and a bit.
local STEP_UP = 0.55 -- metres
-- Ground that drops by up to this in a turn is followed down, as on a ramp. For a
-- fast body in a long turn, it is this many times the way along the ground.
local STICK_DOWN = 0.3 -- metres
local STICK_DOWN_SLOPE = 1.2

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
    local position = sim:get_position(self)
    if position then
        sim:set_position(self, sim:add_offset(position, speed * sim.turn_seconds))
    end
    sim:set_velocity(self, speed)
    keep(self, "jumping", nil)
    keep(self, "landed_at", nil)
    keep(self, "left_ground_at", nil)
    keep(self, "jump_pressed_at", nil)
end

-- Moves the body of `self` for one turn. Call it every turn, with no push to
-- stand still, or the body hangs in the air.
function movement.step(self: types.Self<Moving>, sim: types.Sim, wish: Wish)
    local position = sim:get_position(self)
    if not sim:has_body(self) or not position then
        return
    end
    if self.flying then
        fly(self, sim, wish)
        return
    end
    local seconds = sim.turn_seconds
    local grounded = sim:is_on_ground(self)
    local landed_at = self.landed_at
    local left_ground_at = self.left_ground_at
    local jump_pressed_at = self.jump_pressed_at
    local jumping = self.jumping == true
    -- The position where it arrives is the new safe position.
    local safe_position: types.Position = self.safe_position or position
    if not self.safe_position or self.safe_travels ~= self.travels then
        safe_position = position
        self.safe_position = position
        self.safe_travels = self.travels
    end
    -- Left the ground without jumping.
    local stepped_off = not grounded and landed_at ~= nil

    local push, asking = take_push(self, wish.push)
    local change = if grounded then GROUND_BRAKE else AIR_BRAKE
    if asking then
        change = if grounded then GROUND_PICK_UP else AIR_PICK_UP
    end
    local before = self.velocity
    local speed = if wish.sprint then SPRINT_SPEED else movement.RUN_SPEED
    local along = approach(vector.create(before.x, 0, before.z), push * speed, change * seconds)

    if grounded then
        landed_at = landed_at or sim:get_world_time()
        left_ground_at = nil
    elseif stepped_off then
        landed_at = nil
        left_ground_at = sim:get_world_time()
    end
    if wish.jump_pressed then
        jump_pressed_at = sim:get_world_time()
    end
    local can_jump = grounded
        or left_ground_at ~= nil and sim:get_seconds_since(left_ground_at) < LATE_JUMP
    local jump = can_jump
        and jump_pressed_at ~= nil
        and sim:get_seconds_since(jump_pressed_at) < EARLY_JUMP
    if jump then
        landed_at = nil
        left_ground_at = nil
        jump_pressed_at = nil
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
        -- The average speed of the turn, so that a jump is the same at every tick rate.
        move = vector.create(along.x, (rise + velocity.y) / 2, along.z)
    end

    sim:move(self, move, if velocity.y > 0 then RISE_GRAVITY else FALL_GRAVITY, STEP_UP)
    -- Stay on ramps that lead down.
    if walking and not sim:is_on_ground(self) then
        local way = vector.magnitude(along) * seconds
        sim:stick_to_ground(self, math.max(STICK_DOWN, way * STICK_DOWN_SLOPE))
    end
    local now = sim:get_position(self) or position
    -- The velocity does not change by itself when something overhead stops a
    -- jump.
    if
        not walking
        and move.y > 1
        and sim:get_position_offset(position, now).y < 0.25 * move.y * seconds
    then
        velocity = vector.create(velocity.x, 0, velocity.z)
        jumping = false
    end
    sim:set_velocity(self, velocity)

    if sim:has_fallen(self) then
        sim:set_position(self, safe_position)
        sim:set_velocity(self, NO_PUSH)
        self.falls = (self.falls or 0) + 1
        landed_at = nil
        left_ground_at = nil
        jump_pressed_at = nil
        jumping = false
    elseif
        landed_at
        and sim:get_seconds_since(landed_at) >= SAFE_AFTER
        and vector.magnitude(sim:get_position_offset(safe_position, now)) > 0
        and sim:find_ground(self, sim:add_offset(now, vector.create(0, 0.25, 0)), 0.75)
    then
        self.safe_position = now
    end
    keep(self, "landed_at", landed_at)
    keep(self, "left_ground_at", left_ground_at)
    keep(self, "jump_pressed_at", jump_pressed_at)
    keep(self, "jumping", if jumping then true else nil)
end

return movement
