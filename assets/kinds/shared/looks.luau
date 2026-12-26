-- Looks that several kinds share.

local types = require("@sim")

local looks = {}

local NOSE_COLOR = vector.create(0.80, 0.95, 0.80)

-- Each lock of a dungeon has its own colour, which its key has too.
local LOCK_COLORS = {
    vector.create(0.80, 0.16, 0.14),
    vector.create(0.16, 0.36, 0.85),
    vector.create(0.70, 0.25, 0.75),
}

-- A capsule as large as a character's body, with a nose that shows which way
-- it faces.
function looks.make_body(color: vector): types.Look
    return {
        {
            shape = "capsule",
            size = vector.create(0.7, 1.6, 0.7),
            middle = vector.create(0, 0.8, 0),
            color = color,
        },
        {
            shape = "box",
            size = vector.create(0.22, 0.22, 0.22),
            middle = vector.create(0.36, 1.2, 0),
            color = NOSE_COLOR,
        },
    }
end

-- An object that fills its `box`.
function looks.make_box(box: vector, color: vector): types.Look
    return { { shape = "box", size = box, middle = box / 2, color = color } }
end

function looks.add_box(look: types.Look, size: vector, middle: vector, color: vector)
    table.insert(look, { shape = "box" :: "box", size = size, middle = middle, color = color })
end

function looks.get_lock_color(lock: number): vector
    return LOCK_COLORS[lock % #LOCK_COLORS + 1]
end

return looks
