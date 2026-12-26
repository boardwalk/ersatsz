-- Looks that several kinds share.

local types = require("@sim")

local looks = {}

-- Each lock of a dungeon has its own colour, which its key has too.
local LOCK_COLORS = {
    vector.create(0.80, 0.16, 0.14),
    vector.create(0.16, 0.36, 0.85),
    vector.create(0.70, 0.25, 0.75),
}

-- A person as tall as a character's body.
function looks.make_body(color: vector): types.Look
    return {
        {
            shape = "model",
            file = "models/mannequin.glb",
            height = 1.6,
            color = color,
            stand = "Idle_Loop",
            jump = "Jump_Start",
            jump_start = 0.17,
            fall = "Jump_Loop",
            paces = {
                { clip = "Walk_Loop", speed = 0.92 },
                { clip = "Jog_Fwd_Loop", speed = 5.9 },
                { clip = "Sprint_Loop", speed = 8.9 },
            },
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
