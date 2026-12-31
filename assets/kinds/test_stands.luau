-- Makes all objects of the test ground (test_ground.luau). Whoever uses it starts over: it
-- removes everything and makes it again, so that a trap, a door or a baddie is there at once.

local grounds = require("@dungeon")
local bodies = require("@game/kinds/shared/bodies")
local looks = require("@game/kinds/shared/looks")
local stands = require("@game/dungeon/stands")
local types = require("@sim")

type Stands = {
    -- True once it has made them.
    is_done: boolean?,
}
type Self = types.Self<Stands>

local CELL = 0.5 -- metres
-- Everything on the ground is this near, in metres.
local REACH = 150
-- In metres. The portal's middle is this far above its foot.
local PORTAL_MIDDLE = vector.create(0, 1.5, 0)
local SIGN = vector.create(-3, 0, -2.5)
local SIZE = vector.create(0.8, 1, 0.8)
local COLOR = vector.create(0.85, 0.45, 0.10)

local function make_orientation(sim: types.Sim, yaw: number, angles: grounds.Angles?): types.Orientation
    if not angles then
        return sim:make_orientation(yaw)
    end
    return sim:make_orientation(yaw + (angles.yaw or 0), angles.pitch, angles.roll)
end

local function make_stand(self: Self, sim: types.Sim, corner: types.Position, placed: stands.Placed)
    local yaw = stands.get_yaw(placed)
    local function get_position(at: vector): types.Position
        return sim:add_offset(corner, placed.at * CELL + stands.rotate(placed, at))
    end
    sim:make("signpost", get_position(SIGN), { text = placed.stand.name }, sim:make_orientation(yaw))
    for _, object in placed.stand.objects do
        local values = table.clone(object.values)
        local at = get_position(object.at)
        local orientation = make_orientation(sim, yaw, object.angles)
        if object.kind == "portal" then
            at = sim:add_offset(at, sim:rotate(orientation, -PORTAL_MIDDLE))
            local to = object.leads_to
            values.leads_to = if to then get_position(to.at) else sim:add_offset(corner, stands.ARRIVAL * CELL)
            values.exit_orientation = if to
                then make_orientation(sim, yaw, to.angles)
                else sim:make_orientation()
        elseif values.door_offset then
            values.door_offset = stands.rotate(placed, values.door_offset)
        end
        sim:make(object.kind, at, values, orientation)
    end
end

local function make_all(self: Self, sim: types.Sim)
    local position = sim:get_position(self)
    if not position then
        return
    end
    local corner = sim:add_offset(position, stands.RESET * -CELL)
    for _, placed in stands.PLACED do
        make_stand(self, sim, corner, placed)
    end
    sim:make("signpost", sim:add_offset(position, vector.create(1.5, 0, 0)), { text = "Use the block to start over" })
end

local test_stands: types.Kind<Stands> = {
    step = function(self, sim)
        if not self.is_done then
            self.is_done = true
            make_all(self, sim)
        end
    end,
    use = function(self, sim, who)
        for _, other in sim:find_near(self, REACH) do
            if other.kind ~= "character" and other ~= self then
                sim:destroy(other)
            end
        end
        -- The old keys open nothing.
        for _, held in sim:get_held(who) do
            if held.kind == "key" then
                sim:destroy(held)
            end
        end
        make_all(self, sim)
    end,
    get_body = function()
        return bodies.make_box(SIZE)
    end,
    get_look = function()
        return looks.make_box(SIZE, COLOR)
    end,
}

return test_stands
