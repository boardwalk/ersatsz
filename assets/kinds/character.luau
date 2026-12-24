-- A player's character. It reads its player's controls, moves, uses and drops
-- objects, and swings. The skill in slot 1 is the swing, a blade that sweeps
-- across the front and hurts what it touches.

local types = require("@sim")
local movement = require("./shared/movement")

type Character = movement.Moving & {
    -- The object that `use` would use now, for the client to show.
    usable: types.Object?,
    -- The tick of the swing that it is in, from 1, while it swings.
    swing: number?,
    -- The ids that this swing has hurt, with a space before and after each.
    swing_hurt: string?,
    -- The shape of the blade while it is out. See `find_hits`.
    hit_from: vector?,
    hit_to: vector?,
    hit_radius: number?,
    -- The direction on the ground, the player's own turning of the camera and
    -- the angle of the stick when the push began, in radians.
    steer_way: number?,
    steer_turned: number?,
    steer_angle: number?,
}
type Self = types.Self<Character>

local EAST = vector.create(1, 0, 0)

-- The stick keeps its direction on the ground while the camera turns by
-- itself, until the stick changes direction by more than this.
local STEER_AGAIN = math.rad(25)

-- In metres, from USE_FROM above the feet to the nearest point of the object.
local USE_REACH = 1.75
local USE_FROM = 0.8
-- Facing does not matter for objects this near.
local AT_FEET = 0.5
-- Objects further away than this are not looked at.
local USE_SEARCH = 16

-- Dropped objects land in front of the character, or under its feet if there
-- is no room or the ground differs too much. In metres.
local DROP_REACH = 64
local DROP_FROM = 0.5
local DROP_BEFORE = 0.8
local DROP_ROUND = 0.2
local DROP_OVER = 0.8
local DROP_STEP = 1.0

local SWING_TICKS = 18 -- 0.3 seconds
-- The blade is out from this tick of the swing to this one.
local BLADE_FIRST = 3
local BLADE_LAST = 10
-- It sweeps from this angle on one side of the front to the other.
local BLADE_SIDE = math.rad(60)
-- In metres. The length is from the middle of the character, without the
-- rounded end.
local BLADE_HEIGHT = 0.8
local BLADE_START = 0.3
local BLADE_LENGTH = 1.8
local BLADE_RADIUS = 0.35
-- The size of the ball that looks for walls. It has to be thinner than the
-- character, who can stand against one.
local BLADE_CLEAR = 0.2

-- A touch counts as landing on something if its normal points up this much.
local LANDED = 0.5

-- Returns an angle between -pi and pi.
local function wrap_angle(angle: number): number
    return (angle + math.pi) % (2 * math.pi) - math.pi
end

-- Turns the stick into a push along the ground: east and south. The camera's
-- yaw says which way is forward, in half turns. Without a camera, it is north.
local function get_push(self: Self, sim: types.Sim): vector
    local stick = sim:get_control(self, "move")
    local length = math.sqrt(stick.x * stick.x + stick.y * stick.y)
    if length == 0 then
        if self.steer_way ~= nil then
            self.steer_way = nil
            self.steer_turned = nil
            self.steer_angle = nil
        end
        return vector.create(0, 0, 0)
    end
    local camera = sim:get_control(self, "camera")
    local turned = camera.z * math.pi
    -- 0 is straight ahead and a right turn is negative.
    local angle = math.atan2(-stick.x, stick.y)
    local way: number = self.steer_way or 0
    local start_turned = self.steer_turned or 0
    local start_angle = self.steer_angle or 0
    if self.steer_way == nil or math.abs(wrap_angle(angle - start_angle)) > STEER_AGAIN then
        way = camera.x * math.pi + angle
        start_turned = turned
        start_angle = angle
        self.steer_way = way
        self.steer_turned = turned
        self.steer_angle = angle
    end
    local heading = way + (turned - start_turned) + wrap_angle(angle - start_angle)
    return vector.create(-math.sin(heading), 0, -math.cos(heading)) * math.min(length, 1)
end

-- Returns the offset from the point that the character reaches from to the
-- nearest point of an object.
local function get_reach_offset(self: Self, sim: types.Sim, other: types.Object): vector
    local to = sim:get_offset(self, other) - vector.create(0, USE_FROM, 0)
    local box = other.box
    if box then
        local function get_nearest(low: number, length: number): number
            return math.clamp(0, low, low + math.max(length, 0))
        end
        to = vector.create(get_nearest(to.x, box.x), get_nearest(to.y, box.y), get_nearest(to.z, box.z))
    end
    return to
end

-- Finds the nearest usable object within reach, and not behind unless at the
-- feet.
local function find_usable(self: Self, sim: types.Sim): types.Object?
    local facing = self.facing or EAST
    local found: types.Object? = nil
    local nearest = USE_REACH
    for _, other in sim:find_near(self, USE_SEARCH) do
        local offset = get_reach_offset(self, sim, other)
        local distance = vector.magnitude(offset)
        local behind = math.sqrt(offset.x * offset.x + offset.z * offset.z) > AT_FEET
            and offset.x * facing.x + offset.z * facing.z < 0
        local nearer = distance < nearest or (found == nil and distance == nearest)
        if not behind and nearer and sim:is_usable(other) then
            found = other
            nearest = distance
        end
    end
    return found
end

-- Uses an object that the character holds: with the object in front if there
-- is one, and by itself if not.
local function use_held(self: Self, sim: types.Sim, held: types.Object?, faced: types.Object?)
    if held and held.owner == self then
        if faced then
            sim:use(faced, held)
        else
            sim:use(held)
        end
    end
end

local function find_ground_below(self: Self, sim: types.Sim, place: types.Place): types.Place?
    local from = sim:add_offset(place, vector.create(0, DROP_FROM, 0))
    return sim:find_ground(self, from, DROP_FROM + DROP_REACH)
end

-- Puts down an object that the character holds. It keeps it if there is no
-- ground.
local function drop(self: Self, sim: types.Sim, held: types.Object?)
    local feet = sim:get_place(self)
    if not held or held.owner ~= self or not feet then
        return
    end
    local below = find_ground_below(self, sim, feet)
    local offset = (self.facing or EAST) * DROP_BEFORE
    local over = sim:add_offset(feet, vector.create(0, DROP_OVER, 0))
    local clear = sim:measure_clear(self, over, offset, DROP_ROUND)
    local ahead = find_ground_below(self, sim, sim:add_offset(feet, offset * (clear / DROP_BEFORE)))
    local at = below
    if below and ahead and math.abs(sim:get_place_offset(below, ahead).y) <= DROP_STEP then
        at = ahead
    end
    if at then
        sim:give(held, at)
    end
end

-- Moves the blade to its place for a tick of the swing, along the ground and no
-- further than the first wall.
local function move_blade(self: Self, sim: types.Sim, tick: number)
    local feet = sim:get_place(self)
    if not feet then
        return
    end
    local done = (tick - BLADE_FIRST) / (BLADE_LAST - BLADE_FIRST)
    local angle = (2 * done - 1) * BLADE_SIDE
    local facing = self.facing or EAST
    local cos, sin = math.cos(angle), math.sin(angle)
    local way = vector.create(facing.x * cos - facing.z * sin, 0, facing.x * sin + facing.z * cos)
    local up = sim:get_ground_normal(self)
    way = vector.normalize(way - up * vector.dot(way, up))
    local middle = vector.create(0, BLADE_HEIGHT, 0)
    local from = sim:add_offset(feet, middle)
    local length = sim:measure_clear(self, from, way * BLADE_LENGTH, BLADE_CLEAR)
    self.hit_from = middle + way * math.min(BLADE_START, length)
    self.hit_to = middle + way * length
    self.hit_radius = BLADE_RADIUS
end

-- Hurts whatever the blade touches, once in each swing.
local function send_hurt_to_touched(self: Self, sim: types.Sim)
    for _, other in sim:find_hits(self) do
        local name = `{other} `
        local hurt = self.swing_hurt or " "
        if other.kind ~= "character" and not string.find(hurt, " " .. name, 1, true) then
            sim:send(other, "hurt")
            self.swing_hurt = hurt .. name
        end
    end
end

local function step_swing(self: Self, sim: types.Sim)
    local swing = self.swing
    if swing == nil then
        if sim:is_pressed(self, "slot_1") then
            self.swing = 1
        end
        return
    end
    send_hurt_to_touched(self, sim)
    local tick = swing + 1
    if tick >= BLADE_FIRST and tick <= BLADE_LAST then
        move_blade(self, sim, tick)
    elseif self.hit_radius then
        self.hit_from = nil
        self.hit_to = nil
        self.hit_radius = nil
    end
    if tick <= SWING_TICKS then
        self.swing = tick
    else
        self.swing = nil
        self.swing_hurt = nil
    end
end

-- Tells whatever it stands on. Most kinds ignore it.
local function report_landing(self: Self, sim: types.Sim)
    for _, touch in sim:get_touches(self) do
        if touch.normal.y > LANDED then
            sim:send(touch.object, "landed_on")
        end
    end
end

local character: types.Kind<Character> = {
    -- Choices that the player makes in a panel.
    requests = {
        use = { object = "object" },
        drop = { object = "object" },
    },
    step = function(self, sim)
        if not sim:has_body(self) then
            return
        end
        local faced = find_usable(self, sim)
        if self.usable ~= faced then
            self.usable = faced
        end
        for _, request in sim:get_requests(self) do
            if request.what == "use" then
                use_held(self, sim, request.object, faced)
            elseif request.what == "drop" then
                drop(self, sim, request.object)
            end
        end
        if faced and sim:is_pressed(self, "use") then
            sim:use(faced)
        end
        movement.step(self, sim, {
            push = get_push(self, sim),
            jump = sim:is_held(self, "jump"),
            jump_pressed = sim:is_pressed(self, "jump"),
            down = sim:is_held(self, "down"),
        })
        -- After moving, because the blade starts from the new place.
        step_swing(self, sim)
        if not self.flying then
            report_landing(self, sim)
        end
    end,
}

return character
