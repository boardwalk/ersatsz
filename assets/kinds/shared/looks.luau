-- Looks that several kinds share.

local types = require("@sim")

local looks = {}

-- Each lock of a dungeon has its own colour, which its key has too.
local LOCK_COLORS = {
    vector.create(0.80, 0.16, 0.14),
    vector.create(0.16, 0.36, 0.85),
    vector.create(0.70, 0.25, 0.75),
}

local WEAPON_COLOR = vector.create(0.78, 0.80, 0.84)
local GUARD_COLOR = vector.create(0.32, 0.24, 0.16)

-- Returns the boxes of a weapon in the right hand, which holds it near one end. In
-- the hand, y is along the fingers and z towards the thumb.
local function make_weapon(length: number): { types.Attached }
    local palm = vector.create(-0.03, 0.08, 0)
    local function make_part(size: vector, from_palm: number, color: vector): types.Attached
        return {
            bone = "hand_r",
            size = size,
            middle = palm + vector.create(0, 0, from_palm),
            color = color,
        }
    end
    return {
        make_part(vector.create(0.03, 0.07, length), 0.08 + length / 2, WEAPON_COLOR),
        make_part(vector.create(0.05, 0.22, 0.04), 0.08, GUARD_COLOR),
        make_part(vector.create(0.04, 0.04, 0.24), -0.02, GUARD_COLOR),
    }
end

-- A person as tall as a character's body, with a weapon as long as `weapon`, in
-- metres.
function looks.make_body(color: vector, weapon: number): types.Look
    return {
        {
            shape = "model",
            file = "models/mannequin.glb",
            height = 1.6,
            color = color,
            attached = make_weapon(weapon),
        },
    }
end

-- A box with its lowest corner at the object's position, as `bodies.make_box`.
function looks.make_box(size: vector, color: vector): types.Look
    return { { shape = "box", size = size, middle = size / 2, color = color } }
end

function looks.add_box(look: types.Look, size: vector, middle: vector, color: vector)
    table.insert(look, { shape = "box" :: "box", size = size, middle = middle, color = color })
end

function looks.get_lock_color(lock: number): vector
    return LOCK_COLORS[lock % #LOCK_COLORS + 1]
end

return looks
