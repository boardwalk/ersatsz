-- A character that can do just enough for the checks of the engine: it runs, jumps
-- and flies, and it uses objects and puts them down. The game's own character has
-- nothing to do with it, so that the game can change without changing these checks.

local types = require("@sim")

type Character = {
    -- The position that it was first at.
    start: types.Position?,
    falls: number?,
    flying: boolean?,
    account_flags: string?,
}
type Self = types.Self<Character>

local RUN_SPEED = 6 -- metres a second
local FLY_SPEED = 20
local JUMP_SPEED = 12
local GRAVITY = 28 -- metres a second squared
local STEP_UP = 0.55 -- metres
local STICK_DOWN = 0.3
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
    local position = sim:get_position(self)
    local up = (if sim:is_held(self, "jump") then 1 else 0) - (if sim:is_held(self, "fly_down") then 1 else 0)
    local velocity = (push + UP * up) * FLY_SPEED
    if position then
        sim:set_position(self, sim:add_offset(position, velocity * sim.turn_seconds))
    end
    sim:set_velocity(self, velocity)
end

local function run(self: Self, sim: types.Sim, push: vector)
    local along = push * RUN_SPEED
    local fall = GRAVITY * sim.turn_seconds
    if sim:is_on_ground(self) and not sim:is_pressed(self, "jump") then
        -- Along the slope, and pressed onto it.
        local normal = sim:get_ground_normal(self)
        local velocity = along - UP * (vector.dot(normal, along) / normal.y)
        sim:move(self, velocity - normal * fall, GRAVITY, STEP_UP)
        if not sim:is_on_ground(self) then
            sim:stick_to_ground(self, STICK_DOWN)
        end
        sim:set_velocity(self, velocity)
        return
    end
    local rise = if sim:is_on_ground(self) then JUMP_SPEED else self.velocity.y
    local velocity = along + UP * (rise - fall)
    sim:move(self, velocity, GRAVITY, STEP_UP)
    sim:set_velocity(self, velocity)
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
        run(self, sim, push)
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
        return { shape = "capsule", from = UP * 0.35, to = UP * 1.25, radius = if self.flying then 0 else 0.35 }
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
