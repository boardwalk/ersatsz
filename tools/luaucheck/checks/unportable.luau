-- Tests of the rule against numbers that differ between machines. Each line
-- with a mistake is marked with the name that must be reported.

local x = 3

local allowed = math.sin(x) + math.sqrt(x) + math.pi + x * x
local with_vectors = vector.magnitude(vector.zero)

local raised = x ^ 2 -- wrong: ^
raised ^= 0.5 -- wrong: ^
local grown = math.exp(x) -- wrong: math.exp
local by_name = math.log -- wrong: math.log
local between = vector.angle(vector.one, vector.zero) -- wrong: vector.angle

return { allowed, with_vectors, raised, grown, by_name(x), between }
