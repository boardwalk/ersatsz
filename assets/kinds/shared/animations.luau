-- Animations of the mannequin (`looks.make_body`) that several kinds share.

local types = require("@sim")

local animations = {}

-- Slower than this, in metres a second, it stands.
local STAND_SPEED = 0.2
-- Off the ground for less than this, in seconds, it does not fall: that is only a
-- step or a bump.
local FALL_DELAY = 0.12
local RAMP_DELAY = 0.02

local STAND: types.Clip = { clip = "Idle_Loop" }
-- The feet leave the ground at this second of the clip.
local JUMP: types.Clip = { clip = "Jump_Start", from = 0.17, once = true }
local FALL: types.Clip = { clip = "Jump_Loop" }
-- `Jog_Fwd_Loop` is left out: its strides are so long that running looks slow.
local STEP: types.Steps = {
    paces = {
        { clip = "Walk_Loop", speed = 0.92 },
        { clip = "Sprint_Loop", speed = 8.9 },
    },
}

-- In `Sword_Attack`, the blade cuts across between these seconds.
local CUT_FROM = 0.33
local CUT_TO = 0.47
-- In `Spell_Simple_Enter`, the arm starts to go up here, and is up here.
local RAISE_FROM = 0.1
local RAISE_TO = 0.47
local LOWER_TICKS = 26 -- for the arm to go down again
-- An attack is fast, so it has to show at once.
local ATTACK_FADE = 0.05

local TICKS_PER_SECOND = 60

-- The bone above the hips. Attacks on the move leave the legs alone.
local UPPER_BODY = "spine_01"

local function is_moving(motion: types.Motion): boolean
    return not motion.on_ground or motion.speed > STAND_SPEED
end

-- For a body that `movement` moves. It also goes up for a tick when it runs off the top of
-- a ramp, which is no jump.
function animations.get_moving(motion: types.Motion): types.Animation
    if not motion.on_ground then
        if motion.rise > 0 and motion.air_seconds > RAMP_DELAY then
            return JUMP
        elseif motion.air_seconds > FALL_DELAY then
            return FALL
        end
    end
    return if motion.speed > STAND_SPEED then STEP else STAND
end

-- For a tick of a melee attack, with its style. The blade cuts across while the hit shape is out.
function animations.get_melee_attack(
    motion: types.Motion,
    tick: number,
    style: { first: number, last: number }
): types.Clip
    local at: number
    if tick < style.first then
        at = math.max(CUT_FROM - (style.first - tick) / TICKS_PER_SECOND, 0)
    elseif tick <= style.last then
        local done = (tick - style.first) / (style.last - style.first)
        at = CUT_FROM + (CUT_TO - CUT_FROM) * done
    else
        at = CUT_TO + (tick - style.last) / TICKS_PER_SECOND
    end
    return {
        clip = "Sword_Attack",
        at = at,
        above = if is_moving(motion) then UPPER_BODY else nil,
        fade = ATTACK_FADE,
    }
end

-- For a tick of a ranged attack, with its style. The arm is up when the projectile leaves.
function animations.get_ranged_attack(
    tick: number,
    style: { ticks: number, leaves: number }
): types.Clip
    local lower = style.ticks - LOWER_TICKS
    if tick <= style.leaves then
        local at = RAISE_FROM + (RAISE_TO - RAISE_FROM) * tick / style.leaves
        return { clip = "Spell_Simple_Enter", at = at, above = UPPER_BODY, fade = ATTACK_FADE }
    elseif tick <= lower then
        local at = (tick - style.leaves) / TICKS_PER_SECOND
        return { clip = "Spell_Simple_Shoot", at = at, above = UPPER_BODY, fade = ATTACK_FADE }
    end
    return { clip = "Spell_Simple_Exit", at = (tick - lower) / TICKS_PER_SECOND, above = UPPER_BODY }
end

-- Slower than in the file, which gives it more weight. It takes 3.4 seconds.
animations.DEATH = { clip = "Death01", speed = 0.7, once = true } :: types.Animation

return animations
