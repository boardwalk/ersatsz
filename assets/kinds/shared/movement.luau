-- Walking, jumping and flying for a dynamic body. Characters and baddies share it. It moves
-- the body only with forces, so whatever hits it can knock it back, and it pushes back on
-- what it stands on. The numbers are meant to be tuned: `reload_scripts` changes them while
-- the game runs.
--
-- The body hangs above its feet on a spring. It goes along the ground with as much force as
-- its grip allows, and a hard hit takes the grip away for a moment.

local types = require("@sim")
local bodies = require("@game/kinds/shared/bodies")

-- The values that this script keeps on the object that it moves.
export type Moving = {
    -- The world times when it last came to the ground and ran off it. Each is only set
    -- while that is where it is, and a jump clears both.
    landed_at: number?,
    left_ground_at: number?,
    -- The world time when it left the ground in any way, while it is in the air.
    in_air_since: number?,
    -- In the air with its legs drawn up, because there is still a step where they would be.
    tucked: boolean?,
    -- Not upright, after a portal that turned it. It cannot do anything until it is.
    tilted: boolean?,
    -- The world time of the last press of jump that has not made it jump.
    jump_pressed_at: number?,
    -- Rising from a jump that is still held.
    jumping: boolean?,
    -- The share of its grip that a hit has left, while some is missing.
    grip: number?,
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

type Self = types.Self<Moving>

local movement = {}

movement.RUN_SPEED = 6 -- metres a second
local SPRINT_SPEED = 9 -- metres a second
local FLY_SPEED = 20 -- metres a second, each way

-- It changes its speed along the ground by up to this, in metres a second squared.
local GRIP = 60
-- Times that while it turns back.
local REVERSE = 2
local AIR_PICK_UP = 25
local AIR_BRAKE = 6

-- The spring that holds the body above the ground, in radians a second. Higher is stiffer.
local SPRING = 25
-- The most that it presses on what it stands on, in newtons. Standing still takes 785.
local MOST_PRESS = 1200
-- The most force that it pushes other bodies with, in newtons.
local MOST_PUSH = 600

-- A hit that changes its speed by less than this does nothing more, in metres a second, and
-- one of this much more takes all its grip.
local HIT_FROM = 0.5
local HIT_ALL = 2.5
-- It stands up this fast after a tilted portal, in radians a second.
local STAND_UP = 6
-- Closer to upright than this counts as standing: the cosine of 2 degrees.
local UPRIGHT = 0.9994

-- Its grip comes back within this time, in seconds: slowly first, and then faster.
local GRIP_BACK = 0.8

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

-- Ground up to this far above the feet lifts them: a cell and a bit. In metres.
local STEP_UP = 0.6
-- The same for one who lands, whose body goes down to the feet.
local LAND_UP = 0.1
-- Ground that drops by up to this in a turn is followed down, as on a ramp. For a fast body
-- in a long turn, it is this many times the way along the ground: as steep as it can walk.
local STICK_DOWN = 0.3
local STICK_DOWN_SLOPE = 1.2
-- Steeper ground than this does not hold it: the cosine of 50 degrees.
local WALKABLE = 0.643
-- The ball that looks for the ground, in metres. It is thinner than the body, which can
-- stand against a wall.
local FOOT = 0.3
-- The feet go through dynamic bodies lighter than this, in kilograms: one cannot stand on a
-- small ball.
local LIGHTEST = 15

local NO_PUSH = vector.create(0, 0, 0)
local UP = vector.create(0, 1, 0)

-- Sets a value only if it differs, so that a body at rest changes nothing.
local function keep(self: any, name: string, value: types.Value?)
    if self[name] ~= value then
        self[name] = value
    end
end

local function get_flat(v: vector): vector
    return vector.create(v.x, 0, v.z)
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
local function take_push(self: Self, sim: types.Sim, push: vector): (vector, boolean)
    local ask = vector.magnitude(push)
    local asking = ask > 0.05
    if asking then
        sim:set_orientation(self, sim:make_orientation_along(push))
    end
    return if ask > 1 then push / ask else push, asking
end

-- Turns it upright around its feet, for whoever cannot stand up by itself.
function movement.put_upright(self: Self, sim: types.Sim)
    local orientation = sim:get_orientation(self)
    if sim:rotate(orientation, UP).y < UPRIGHT then
        sim:set_orientation(self, sim:make_orientation_along(get_flat(self.forward)))
    end
    keep(self, "tilted", nil)
end

local function fly(self: Self, sim: types.Sim, wish: Wish)
    movement.put_upright(self, sim)
    local push = take_push(self, sim, wish.push)
    local up = (if wish.jump then 1 else 0) - (if wish.down then 1 else 0)
    sim:set_velocity(self, vector.create(push.x, up, push.z) * FLY_SPEED)
    for _, name in { "jumping", "landed_at", "left_ground_at", "in_air_since", "tucked", "jump_pressed_at", "grip" } do
        keep(self, name, nil)
    end
end

-- Goes on falling, and turns around its middle until it is upright. Returns false if it is.
local function rotate_upright(self: Self, sim: types.Sim): boolean
    local orientation = sim:get_orientation(self)
    local up = sim:rotate(orientation, UP)
    if up.y >= UPRIGHT then
        if self.tilted then
            sim:set_angular_velocity(self, NO_PUSH)
            movement.put_upright(self, sim)
        end
        return false
    end
    local axis = vector.cross(up, UP)
    local across = vector.magnitude(axis)
    local angle = math.atan2(across, up.y)
    -- Upside down, every way is as short.
    local way = if across > 0.001 then axis / across else self.forward
    sim:set_angular_velocity(self, way * math.min(angle / sim.turn_seconds, STAND_UP))
    local before = self.velocity
    local gravity = if before.y > 0 then RISE_GRAVITY else FALL_GRAVITY
    local rise = math.max(before.y - gravity * sim.turn_seconds, -FALL_SPEED_LIMIT)
    sim:set_velocity(self, vector.create(before.x, rise, before.z))
    for _, name in { "jumping", "landed_at", "left_ground_at", "jump_pressed_at" } do
        keep(self, name, nil)
    end
    keep(self, "tilted", true)
    -- Its legs come out once there is room for them.
    keep(self, "tucked", true)
    keep(self, "in_air_since", self.in_air_since or sim:get_world_time())
    return true
end

type Ground = {
    -- The height of the feet above it. Below zero, it is higher than they are.
    height: number,
    normal: vector,
    velocity: vector,
    object: types.Object?,
    position: types.Position,
}

-- Finds ground to stand on, from `up` above the feet down to `reach` below them.
local function find_ground(self: Self, sim: types.Sim, position: types.Position, up: number, reach: number): Ground?
    local middle = sim:add_offset(position, UP * bodies.MIDDLE)
    local hit = sim:cast(self, middle, UP * -(bodies.MIDDLE - FOOT + reach), FOOT, LIGHTEST)
    if not hit then
        return nil
    end
    local height = bodies.MIDDLE - FOOT - hit.distance
    if height < -reach or height > up then
        return nil
    end
    local normal = hit.normal
    if normal.y < WALKABLE then
        -- The ball leans on a slope or on an edge. An edge has level ground behind it.
        local behind = vector.normalize(get_flat(normal)) * -0.02
        local above = sim:add_offset(hit.position, behind + UP * 0.1)
        local top = sim:cast(self, above, UP * -0.2, nil, LIGHTEST)
        if not top or top.normal.y < WALKABLE then
            return nil
        end
        normal = top.normal
    end
    -- Something light under the feet slips away more than it carries.
    local carries = if hit.mass then hit.mass / (hit.mass + bodies.MASS) else 1
    return {
        height = -height,
        normal = normal,
        velocity = hit.velocity * carries,
        object = hit.object,
        position = hit.position,
    }
end

-- Returns the push that attacks since the last turn gave it, in kg m/s.
local function get_knock(self: Self, sim: types.Sim): vector
    local knock = NO_PUSH
    for _, message in sim:get_messages(self) do
        local push: vector? = message.knock
        if message.what == "hurt" and push then
            knock += get_flat(push)
        end
    end
    return knock
end

-- Returns the share of the grip that is left, after the hits since the last turn. Only what
-- the others did counts, and not running into them.
local function update_grip(self: Self, sim: types.Sim, contacts: { types.Contact }, knock: vector): number
    local hit = knock
    for _, contact in contacts do
        local strength = vector.magnitude(contact.impulse)
        if contact.mass and strength > 0 then
            local way = contact.impulse / strength
            local by_other = math.max(vector.dot(contact.velocity, way), 0)
            local by_self = math.max(-vector.dot(contact.own_velocity, way), 0)
            if by_other > 0 then
                hit += contact.impulse * (by_other / (by_other + by_self))
            end
        end
    end
    local grip = math.min((self.grip or 1) + sim.turn_seconds / GRIP_BACK, 1)
    local change = vector.magnitude(get_flat(hit)) / bodies.MASS
    if change > HIT_FROM then
        grip = math.min(grip, 1 - math.min((change - HIT_FROM) / HIT_ALL, 1))
    end
    keep(self, "grip", if grip < 1 then grip else nil)
    return grip * grip
end

-- Takes away the part of a change of speed that would push another body too hard.
local function limit_push(sim: types.Sim, contacts: { types.Contact }, change: vector): vector
    local most = MOST_PUSH / bodies.MASS * sim.turn_seconds
    for _, contact in contacts do
        local away = get_flat(contact.impulse)
        if contact.mass and vector.magnitude(away) > 0 then
            local way = -vector.normalize(away)
            local into = vector.dot(change, way)
            if into > most then
                change -= way * (into - most)
            end
        end
    end
    return change
end

function movement.is_on_ground(self: Self): boolean
    return self.landed_at ~= nil
end

-- Moves the body of `self` for one turn. Call it every turn, with no push to
-- stand still, or the body hangs in the air.
function movement.step(self: Self, sim: types.Sim, wish: Wish)
    local position = sim:get_position(self)
    if not sim:has_body(self) or not position then
        return
    end
    if self.flying then
        fly(self, sim, wish)
        return
    end
    if rotate_upright(self, sim) then
        return
    end
    local seconds = sim.turn_seconds
    local now = sim:get_world_time()
    local before = self.velocity
    local landed_at = self.landed_at
    local left_ground_at = self.left_ground_at
    local jump_pressed_at = self.jump_pressed_at
    local jumping = self.jumping == true
    -- The position where it arrives is the new safe position.
    if not self.safe_position or self.safe_travels ~= self.travels then
        self.safe_position = position
        self.safe_travels = self.travels
    end

    -- Ground that it falls to in this turn counts too. Rising from a jump, there is none.
    local was_grounded = landed_at ~= nil
    local reach = math.max(-before.y * seconds, 0) + 0.02
    if was_grounded then
        reach = math.max(STICK_DOWN, vector.magnitude(get_flat(before)) * seconds * STICK_DOWN_SLOPE)
    end
    -- Without legs, the body can be over a step that is higher than the feet.
    local has_legs = self.in_air_since ~= nil and not self.tucked
    local up = if has_legs then LAND_UP else STEP_UP
    local ground = if jumping and before.y > 0 then nil else find_ground(self, sim, position, up, reach)
    if ground then
        landed_at = landed_at or now
        left_ground_at = nil
    elseif was_grounded then
        landed_at = nil
        left_ground_at = now
    end

    if wish.jump_pressed then
        jump_pressed_at = now
    end
    local can_jump = ground ~= nil or left_ground_at ~= nil and sim:get_seconds_since(left_ground_at) < LATE_JUMP
    local jump = can_jump and jump_pressed_at ~= nil and sim:get_seconds_since(jump_pressed_at) < EARLY_JUMP

    -- Along the ground, and relative to it.
    local contacts = sim:get_contacts(self)
    local knock = get_knock(self, sim)
    local grip = update_grip(self, sim, contacts, knock)
    local push, asking = take_push(self, sim, wish.push)
    local base = if ground then get_flat(ground.velocity) else NO_PUSH
    local wanted = base + push * (if wish.sprint then SPRINT_SPEED else movement.RUN_SPEED)
    local along = get_flat(before)
    local most = if asking then AIR_PICK_UP else AIR_BRAKE
    if ground then
        most = if vector.dot(along - base, push) < 0 then GRIP * REVERSE else GRIP
    end
    along += limit_push(sim, contacts, approach(along, wanted, most * grip * seconds) - along)
    along += knock / bodies.MASS

    local rise = before.y
    if jump then
        -- Half of the turn's gravity, so that a jump is as high at every tick rate.
        rise = JUMP_SPEED - RISE_GRAVITY * seconds / 2
        landed_at, left_ground_at, jump_pressed_at = nil, nil, nil
        jumping = true
    elseif ground then
        jumping = false
        -- The speed that keeps it at the same height: up a slope, or along with the ground.
        local relative = along - base
        local level = ground.velocity.y - (ground.normal.x * relative.x + ground.normal.z * relative.z) / ground.normal.y
        -- A critically damped spring, solved for the end of the turn, so that it is stable at
        -- every tick rate.
        local step = SPRING * seconds
        local speed = (before.y - level - SPRING * step * ground.height) / (1 + 2 * step + step * step)
        if not was_grounded and ground.height > 0 then
            -- It falls until it lands, and not until it is close.
            speed = before.y - level - FALL_GRAVITY * seconds
        end
        -- Never through the ground, so that it lands at once.
        if ground.height > 0 then
            speed = math.max(speed, -ground.height / seconds)
        elseif speed < 0 then
            speed = 0
        end
        rise = level + speed
        if ground.object then
            local press = bodies.MASS * (rise - before.y + 9.81 * seconds)
            sim:push(ground.object, UP * -math.clamp(press, 0, MOST_PRESS * seconds), ground.position)
        end
    else
        if jumping and not wish.jump then
            rise = math.min(rise, SHORT_HOP_SPEED)
            jumping = false
        elseif was_grounded then
            -- Only jumps go up, so running off the top of a ramp does not launch the body.
            rise = math.min(rise, 0)
        end
        if rise <= 0 then
            jumping = false
        end
        rise = math.max(rise - (if rise > 0 then RISE_GRAVITY else FALL_GRAVITY) * seconds, -FALL_SPEED_LIMIT)
    end
    local velocity = along + UP * rise
    sim:set_velocity(self, velocity)
    local tucked = false
    if not landed_at and not has_legs then
        -- The legs come out when the turn ends. In a step, they would throw the body out.
        local ends_at = sim:add_offset(position, velocity * seconds)
        tucked = find_ground(self, sim, ends_at, STEP_UP, 0) ~= nil
    end

    if sim:has_fallen(self) then
        sim:set_position(self, self.safe_position or position)
        sim:set_velocity(self, NO_PUSH)
        self.falls = (self.falls or 0) + 1
        landed_at, left_ground_at, jump_pressed_at = nil, nil, nil
        jumping = false
    elseif
        landed_at
        and sim:get_seconds_since(landed_at) >= SAFE_AFTER
        and vector.magnitude(sim:get_position_offset(self.safe_position or position, position)) > 0
        and sim:find_ground(self, sim:add_offset(position, UP * 0.25), 0.75)
    then
        self.safe_position = position
    end
    keep(self, "landed_at", landed_at)
    keep(self, "left_ground_at", left_ground_at)
    keep(self, "in_air_since", if landed_at then nil else self.in_air_since or now)
    keep(self, "tucked", if tucked then true else nil)
    keep(self, "jump_pressed_at", jump_pressed_at)
    keep(self, "jumping", if jumping then true else nil)
end

return movement
