-- A character that can do just enough for the checks of the engine: it runs, jumps
-- and flies, and it uses objects and puts them down. The game's own character has
-- nothing to do with it, so that the game can change without changing these checks.

local types = require("@sim")

type Character = {
    -- The position that it was first at.
    start: types.Position?,
    falls: number?,
    flying: boolean?,
    -- True while it stands or runs on something.
    grounded: boolean?,
    account_flags: string?,
}
type Self = types.Self<Character>

local RUN_SPEED = 6 -- metres a second
local FLY_SPEED = 20
local JUMP_SPEED = 12
local GRAVITY = 28 -- metres a second squared
local STEP_UP = 0.6 -- metres
local STICK_DOWN = 0.3
-- The share of the gap to the ground that it closes in a tick.
local RISE = 0.3
-- In metres above the feet: the middle of the body. The ball that looks for the ground is
-- thinner than the body, which can stand against a wall.
local MIDDLE = 1.075
local FOOT = 0.3
local MASS = 80 -- kilograms
local SEARCH = 8 -- for something to use
local UP = vector.create(0, 1, 0)

-- The camera's yaw, turned by hand, turns the push. Its other part does nothing.
local function get_push(self: Self, sim: types.Sim): vector
    local stick = sim:get_control(self, "move")
    if vector.magnitude(stick) == 0 then
        return vector.zero
    end
    local yaw = sim:get_control(self, "camera").z * math.pi
    local east, south = stick.x, -stick.y
    local push = vector.create(
        east * math.cos(yaw) + south * math.sin(yaw),
        0,
        south * math.cos(yaw) - east * math.sin(yaw)
    )
    sim:set_orientation(self, sim:make_orientation_along(push))
    return push
end

local function fly(self: Self, sim: types.Sim, push: vector)
    local up = (if sim:is_held(self, "jump") then 1 else 0) - (if sim:is_held(self, "fly_down") then 1 else 0)
    sim:set_velocity(self, (push + UP * up) * FLY_SPEED)
end

-- The body hangs in the air above its feet, so that it goes over steps. This finds what is
-- below, and returns that with the height of the feet above it.
local function find_ground(self: Self, sim: types.Sim, position: types.Position): (types.Hit?, number)
    -- As far down as it can fall in this turn.
    local reach = MIDDLE + STICK_DOWN + math.max(-self.velocity.y * sim.turn_seconds, 0)
    local hit = sim:cast(self, sim:add_offset(position, UP * MIDDLE), UP * -reach, FOOT)
    if not hit then
        return nil, 0
    end
    local height = MIDDLE - FOOT - hit.distance
    return if height > STEP_UP then nil else hit, -height
end

local function run(self: Self, sim: types.Sim, position: types.Position, push: vector)
    local before = self.velocity
    local along = push * RUN_SPEED
    local hit, height = find_ground(self, sim, position)
    local fall = GRAVITY * sim.turn_seconds
    -- One that falls lands once its feet would go through the ground.
    local lands = hit ~= nil and (self.grounded == true or before.y <= 0 and height + (before.y - fall) * sim.turn_seconds <= 0)
    if lands and sim:is_pressed(self, "jump") then
        self.grounded = nil
        sim:set_velocity(self, along + UP * JUMP_SPEED)
    elseif hit and lands then
        self.grounded = true
        -- Goes along the slope, and closes the gap to the ground within a few ticks.
        local slope = -vector.dot(hit.normal, along) / math.max(hit.normal.y, 0.5)
        local rise = slope - height * RISE / sim.turn_seconds
        sim:set_velocity(self, along + hit.velocity + UP * rise)
    else
        self.grounded = nil
        sim:set_velocity(self, along + UP * (before.y - fall))
    end
end

local function find_usable(self: Self, sim: types.Sim): types.Object?
    local found: types.Object? = nil
    local nearest = math.huge
    for _, other in sim:find_near(self, SEARCH) do
        local reach = sim:get_use_reach(other)
        local distance = vector.magnitude(sim:get_offset(self, other))
        if reach and distance <= reach and distance < nearest then
            found = other
            nearest = distance
        end
    end
    return found
end

-- Puts down an object that it holds, at its feet.
local function drop(self: Self, sim: types.Sim, held: types.Object?)
    local position = sim:get_position(self)
    if held and held.owner == self and position then
        local ground = sim:find_ground(self, sim:add_offset(position, UP / 2), SEARCH)
        if ground then
            sim:give(held, ground)
        end
    end
end

local character: types.Kind<Character> = {
    -- `go` moves it by an offset, and `bind` makes the position there the one that it goes
    -- back to. Both are for checks that need a character somewhere.
    requests = { drop = { object = "object" }, go = { offset = "vector" }, bind = { offset = "vector" } },
    step = function(self, sim)
        if not sim:has_body(self) then
            return
        end
        local position = sim:get_position(self)
        self.start = self.start or position
        -- Holds a value for each tower that it has entered.
        for _, message in sim:get_messages(self) do
            local values: any = self
            values[`{message.what} {message.from}`] = true
        end
        for _, request in sim:get_requests(self) do
            if request.what == "drop" then
                drop(self, sim, request.object)
            elseif request.what == "go" and position then
                sim:travel(self, sim:add_offset(position, request.offset))
            elseif request.what == "bind" and position then
                self.start = sim:add_offset(position, request.offset)
            end
        end
        local usable = find_usable(self, sim)
        if usable and sim:is_pressed(self, "use") then
            sim:use(usable)
        end
        local push = get_push(self, sim)
        if sim:is_pressed(self, "toggle_flying") and self.account_flags == "admin" then
            self.flying = not self.flying
        end
        if self.flying then
            fly(self, sim, push)
            return
        end
        if position then
            run(self, sim, position, push)
        end
        -- `fly_down` takes it back to its start, however far that is, and so does a fall.
        local has_fallen = sim:has_fallen(self)
        if has_fallen then
            self.falls = (self.falls or 0) + 1
        end
        if self.start and (has_fallen or sim:is_pressed(self, "fly_down")) then
            sim:travel(self, self.start)
        end
    end,
    get_body = function(self)
        return {
            shape = "capsule",
            from = UP * 0.9,
            to = UP * 1.25,
            radius = 0.35,
            motion = "dynamic",
            mass = MASS,
            friction = 0,
            gravity = 0,
            locks_rotation = true,
            solid = not self.flying,
        }
    end,
    get_look = function()
        return {
            {
                shape = "box",
                size = vector.create(0.7, 1.6, 0.7),
                middle = vector.create(0, 0.8, 0),
                color = vector.create(0.25, 0.65, 0.35),
            },
        }
    end,
}

return character
