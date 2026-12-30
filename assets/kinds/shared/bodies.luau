-- Bodies that several kinds share: what others bump into, and what attacks hit.

local types = require("@sim")

local bodies = {}

local RADIUS = 0.35 -- metres
local HEIGHT = 1.6

-- After its death animation, the mannequin lies behind its feet, on the floor.
local LYING_FROM, LYING_TO = -0.1, -0.95
local LYING_RADIUS = 0.125

local function make_standing(radius: number): types.Body
    return {
        shape = "capsule",
        from = vector.create(0, RADIUS, 0),
        to = vector.create(0, HEIGHT - RADIUS, 0),
        radius = radius,
    }
end

bodies.STANDING = make_standing(RADIUS)
-- It can still move, but nothing bumps into it or hits it.
bodies.UNTOUCHABLE = make_standing(0)
-- So low that others walk over it.
bodies.LYING = {
    shape = "capsule",
    from = vector.create(LYING_FROM, LYING_RADIUS, 0),
    to = vector.create(LYING_TO, LYING_RADIUS, 0),
    radius = LYING_RADIUS,
} :: types.Body

-- A box with its lowest corner at the object's position.
function bodies.make_box(size: vector): types.Body
    return { shape = "box", size = size, middle = size / 2 }
end

return bodies
