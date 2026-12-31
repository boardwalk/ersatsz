-- A ground for trying things out: `ersatsz --scene made:testing`. Nothing is left to chance,
-- and the planner never places one. assets/dungeon/stands.luau has what is there, and
-- `test_stands` makes the objects.

local grounds = require("@dungeon")
local stands = require("@game/dungeon/stands")
local types = require("@sim")

local SIZE = vector.create(stands.LENGTH, 0, stands.WIDTH)

-- Returns the box on the ground.
local function put_box(placed: stands.Placed, box: grounds.Box): grounds.Box
    local a = placed.at + stands.rotate(placed, box.low)
    local b = placed.at + stands.rotate(placed, box.low + box.size)
    local low = vector.min(a, b)
    return { low = low, size = vector.max(a, b) - low }
end

local test_ground: types.Kind & grounds.Ground = {
    plans = { "testing" },

    get_claim = function(_plan)
        return { size = SIZE, uneven = 0, height = 8 }
    end,

    get_outside = function(_place, _land)
        local parts: { grounds.Part } = {}
        local holes: { grounds.Box } = {}
        for _, placed in stands.PLACED do
            for _, part in placed.stand.parts or {} do
                local box = put_box(placed, part)
                table.insert(parts, { shape = part.shape, low = box.low, size = box.size, high_side = placed.side })
            end
            for _, hole in placed.stand.holes or {} do
                table.insert(holes, put_box(placed, hole))
            end
        end
        return {
            parts = parts,
            holes = holes,
            blocked = {},
            entrance = stands.START,
            objects = { { kind = "test_stands", at = stands.RESET, values = {} } },
            values = {},
        }
    end,
}

return test_ground
