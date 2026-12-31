-- Bodies that several kinds share: what others bump into, and what attacks hit.

local types = require("@sim")

local bodies = {}

local MASS = 80 -- kilograms
local RADIUS = 0.35 -- metres
local HEIGHT = 1.6
-- On the ground, the body hangs this far above the feet, and `movement` holds it there. So
-- it goes over steps of one cell without touching them.
bodies.LEGS = 0.55
bodies.MASS = MASS
bodies.RADIUS = RADIUS
-- From the feet up to the middle of the body.
bodies.MIDDLE = (bodies.LEGS + HEIGHT) / 2

-- After its death animation, the mannequin lies behind its feet, on the floor.
local LYING_FROM, LYING_TO = -0.1, -0.95
local LYING_RADIUS = 0.125

-- `movement` does everything that friction and gravity would do.
local function make_upright(legs: number, solid: boolean): types.Body
    return {
        shape = "capsule",
        from = vector.create(0, legs + RADIUS, 0),
        to = vector.create(0, HEIGHT - RADIUS, 0),
        radius = RADIUS,
        motion = "dynamic",
        mass = MASS,
        friction = 0,
        gravity = 0,
        locks_rotation = true,
        solid = solid,
    }
end

bodies.STANDING = make_upright(bodies.LEGS, true)
-- In the air it goes down to the feet, or a short jump would still get onto a ledge.
bodies.IN_AIR = make_upright(0, true)
-- Turned by a portal, until it stands again: `movement` turns it upright.
bodies.TILTED = table.clone(bodies.STANDING)
bodies.TILTED.locks_rotation = false
-- It can still move, but it goes through everything, and nothing hits it.
bodies.UNTOUCHABLE = make_upright(0, false)
-- So low that others walk over it. Without a script to hold it, it falls by itself.
bodies.LYING = {
    shape = "capsule",
    from = vector.create(LYING_FROM, LYING_RADIUS, 0),
    to = vector.create(LYING_TO, LYING_RADIUS, 0),
    radius = LYING_RADIUS,
    motion = "dynamic",
    mass = MASS,
    friction = 1,
    locks_rotation = true,
} :: types.Body

-- For whoever `movement` moves, while alive. It takes three of the values that that keeps.
function bodies.get_moving(in_air_since: number?, tucked: boolean?, tilted: boolean?): types.Body
    if tilted then
        return bodies.TILTED
    end
    return if in_air_since and not tucked then bodies.IN_AIR else bodies.STANDING
end

-- A box with its lowest corner at the object's position.
function bodies.make_box(size: vector): types.Body
    return { shape = "box", size = size, middle = size / 2 }
end

return bodies
