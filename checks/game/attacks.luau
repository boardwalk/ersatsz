-- An attack button that is pressed just before the last attack ends must count. That is
-- too quick to see by playing.

local types = require("@check")

local FLOOR = { low = vector.create(-20, -1, -20), size = vector.create(40, 1, 40) }

-- Presses the button twice, and returns how many attacks that made. The attack that the
-- first one starts takes `lasts` seconds, and the second comes this long before its end.
local function count_attacks(check: types.Check, button: string, value: string, lasts: number, before: number): number
    local world = check.make_world({ FLOOR })
    local who = world:add_character(vector.zero)
    world:step(4)
    local seen: { count: number, last: number? } = { count = 0 }
    local function step(ticks: number)
        for _ = 1, ticks do
            world:step(1)
            local began_at: number? = world:find_objects("character")[1].values[value]
            if began_at and began_at ~= seen.last then
                seen.count += 1
                seen.last = began_at
            end
        end
    end
    local function push_button()
        world:hold(who, { button })
        step(1)
        world:hold(who, {})
    end
    push_button()
    step(math.round((lasts - before) * 60) - 1)
    push_button()
    step(90)
    return seen.count
end

return function(check: types.Check)
    for _, attack in
        {
            { button = "slot_1", value = "melee_attack_at", lasts = 0.3 },
            { button = "slot_2", value = "ranged_attack_at", lasts = 0.8 },
        }
    do
        local function count(before: number): number
            return count_attacks(check, attack.button, attack.value, attack.lasts, before)
        end
        check.expect(count(0.1) == 2, "a press just before the attack ends starts the next one")
        check.expect(count(0.22) == 1, "a press long before the attack ends does nothing")
        check.expect(count(-0.1) == 2, "a press after the attack starts another")
    end
end
