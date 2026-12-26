-- Animations of the mannequin (`looks.make_body`) that several kinds share.

local types = require("@sim")

local animations = {}

-- Slower than this, in metres a second, it stands.
local STAND_SPEED = 0.2
-- Off the ground for less than this, in seconds, it does not fall: that is only a
-- step or a bump.
local FALL_DELAY = 0.12

local STAND: types.Clip = { clip = "Idle_Loop" }
-- The feet leave the ground at this second of the clip.
local JUMP: types.Clip = { clip = "Jump_Start", from = 0.17, once = true }
local FALL: types.Clip = { clip = "Jump_Loop" }
local STEP: types.Steps = {
    paces = {
        { clip = "Walk_Loop", speed = 0.92 },
        { clip = "Jog_Fwd_Loop", speed = 5.9 },
        { clip = "Sprint_Loop", speed = 8.9 },
    },
}

-- For a body that `movement` moves, where only a jump goes up off the ground.
function animations.get_moving(motion: types.Motion): types.Animation
    if not motion.on_ground then
        if motion.rise > 0 then
            return JUMP
        elseif motion.air_seconds > FALL_DELAY then
            return FALL
        end
    end
    return if motion.speed > STAND_SPEED then STEP else STAND
end

return animations
