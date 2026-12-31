-- A heavy ball that rolls wherever the ground takes it. It hurts whoever it runs into, once,
-- and its weight knocks them away. Whoever makes it says when it goes (`decays_at`).

local types = require("@sim")
local health = require("@game/kinds/shared/health")

type Boulder = {
    -- The ids that it has hurt, with a space before and after each.
    hurt: string?,
}

local RADIUS = 0.75 -- metres
local MASS = 200 -- kilograms
-- It has to come at them this fast, in metres a second. Walking into it does not hurt.
local HURTS_FROM = 2.5
local DAMAGE = 10

local COLOR = vector.create(0.46, 0.43, 0.40)
local STUD_COLOR = vector.create(0.30, 0.27, 0.25)

-- The studs show how it rolls.
local function make_look(): types.Look
    local look: types.Look = { { shape = "sphere", radius = RADIUS, color = COLOR } }
    local size = vector.one * 0.3
    for _, way in { vector.create(1, 0, 0), vector.create(0, 1, 0), vector.create(0, 0, 1) } do
        for _, side in { -1, 1 } do
            local middle = way * (side * (RADIUS - 0.1))
            table.insert(look, { shape = "box" :: "box", size = size, middle = middle, color = STUD_COLOR })
        end
    end
    return look
end
local LOOK = make_look()

local boulder: types.Kind<Boulder> = {
    step = function(self, sim)
        if not sim:has_body(self) then
            return
        end
        for _, contact in sim:get_contacts(self) do
            local other = contact.object
            local strength = vector.magnitude(contact.impulse)
            if other and other.health and not health.is_dead(other) and strength > 0 then
                local name = `{other} `
                local hurt = self.hurt or " "
                -- The push that it got points away from them.
                local speed = -vector.dot(contact.own_velocity, contact.impulse) / strength
                if speed >= HURTS_FROM and not string.find(hurt, " " .. name, 1, true) then
                    sim:send(other, "hurt", { damage = DAMAGE })
                    self.hurt = hurt .. name
                end
            end
        end
    end,
    get_body = function()
        return { shape = "sphere", radius = RADIUS, motion = "dynamic", mass = MASS, friction = 0.8 }
    end,
    get_look = function()
        return LOOK
    end,
}

return boulder
