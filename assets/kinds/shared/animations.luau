-- Animations of the mannequin (`looks.make_body`) that several kinds share.

local types = require("@sim")

local animations = {}

-- Slower than this, in metres a second, it stands.
local STAND_SPEED = 0.2
-- Faster than this up or down, it jumps or falls.
local RISE_SPEED = 3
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
local LOWER = 0.44 -- seconds for the arm to go down again
local HURT_LASTS = 0.33 -- seconds
-- An attack is fast, so it has to show at once.
local ATTACK_FADE = 0.05

-- The bone above the hips. Attacks on the move leave the legs alone.
local UPPER_BODY = "spine_01"

local function is_moving(motion: types.Motion): boolean
    return motion.speed > STAND_SPEED or math.abs(motion.rise) > RISE_SPEED
end

-- For a body that `movement` moves, with the value that says when it left the ground.
function animations.get_moving(motion: types.Motion, in_air_since: number?): types.Animation
    if in_air_since then
        local seconds = motion.world_time - in_air_since
        if motion.rise > 0 and seconds > RAMP_DELAY then
            return JUMP
        elseif seconds > FALL_DELAY then
            return FALL
        end
    end
    return if motion.speed > STAND_SPEED then STEP else STAND
end

-- For a melee attack that began at a world time, with its style. The blade cuts across
-- while the attack can hit.
function animations.get_melee_attack(
    motion: types.Motion,
    began_at: number,
    style: { hits_from: number, hits_until: number }
): types.Clip
    local seconds = motion.world_time - began_at
    local at: number
    if seconds < style.hits_from then
        at = math.max(CUT_FROM - (style.hits_from - seconds), 0)
    elseif seconds <= style.hits_until then
        local done = (seconds - style.hits_from) / (style.hits_until - style.hits_from)
        at = CUT_FROM + (CUT_TO - CUT_FROM) * done
    else
        at = CUT_TO + (seconds - style.hits_until)
    end
    return {
        clip = "Sword_Attack",
        at = at,
        above = if is_moving(motion) then UPPER_BODY else nil,
        fade = ATTACK_FADE,
    }
end

-- For a ranged attack that began at a world time, with its style. The arm is up when the
-- projectile leaves.
function animations.get_ranged_attack(
    motion: types.Motion,
    began_at: number,
    style: { lasts: number, leaves_after: number }
): types.Clip
    local seconds = motion.world_time - began_at
    local lower = style.lasts - LOWER
    if seconds <= style.leaves_after then
        local at = RAISE_FROM + (RAISE_TO - RAISE_FROM) * seconds / style.leaves_after
        return { clip = "Spell_Simple_Enter", at = at, above = UPPER_BODY, fade = ATTACK_FADE }
    elseif seconds <= lower then
        local at = seconds - style.leaves_after
        return { clip = "Spell_Simple_Shoot", at = at, above = UPPER_BODY, fade = ATTACK_FADE }
    end
    return { clip = "Spell_Simple_Exit", at = seconds - lower, above = UPPER_BODY }
end

-- Returns true while something that was hurt at a world time still shows it.
function animations.is_hurt_shown(hurt_at: number, world_time: number): boolean
    return world_time - hurt_at < HURT_LASTS
end

-- For something that was hurt at a world time. Another hit starts it again.
function animations.get_hurt(motion: types.Motion, hurt_at: number): types.Clip
    return {
        clip = "Hit_Chest",
        at = motion.world_time - hurt_at,
        above = UPPER_BODY,
        fade = ATTACK_FADE,
    }
end

-- Slower than in the file, which gives it more weight. It takes 3.4 seconds.
animations.DEATH = { clip = "Death01", speed = 0.7, once = true } :: types.Animation

return animations
