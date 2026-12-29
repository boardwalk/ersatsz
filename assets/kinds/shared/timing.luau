-- For scripts that do something now and then, and not in every turn.

local types = require("@sim")

local timing = {}

-- Returns true in about this many turns of each second, evenly spread, or in all of them if
-- there are fewer.
function timing.is_time_for(sim: types.Sim, times_a_second: number): boolean
    local now = sim:get_world_time()
    return math.floor(now * times_a_second) ~= math.floor((now - sim.turn_seconds) * times_a_second)
end

return timing
