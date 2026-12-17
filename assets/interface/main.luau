-- The interface in the game's window. For now, how things stand, in a panel
-- at the top left: what the window's title used to say.
--
-- The client gives each frame (src/client/main.cpp, interface_facts):
--   frame        the frame's number, which --frames takes to play a
--                recording up to it
--   fps          frames a second, over the last half second
--   drawing_ms   how long drawing a frame took, of which gpu_ms waiting on
--                the graphics card and screen_ms on the screen
--   tick_ms      how long a tick of the game takes
--   status       a few lines from the scene: where the character is, and how
--                the game is going
-- The first four are not there until half a second has gone by.

local host = require("host")

local SIZE = 13
local MARGIN = 6
local GROUND = { 0.05, 0.06, 0.08, 0.72 }
local INK = { 0.88, 0.89, 0.86 }

local function lines_of(facts)
    local lines = {}
    if facts.fps then
        table.insert(lines, string.format("frame %d   %.0f fps", facts.frame, facts.fps))
        table.insert(
            lines,
            string.format("drawing %.1f ms: %.1f on the GPU, %.1f on the screen", facts.drawing_ms, facts.gpu_ms, facts.screen_ms)
        )
        table.insert(lines, string.format("a tick takes %.3f ms", facts.tick_ms))
    else
        table.insert(lines, string.format("frame %d", facts.frame))
    end
    for _, line in facts.status do
        table.insert(lines, line)
    end
    return lines
end

return {
    frame = function(facts, _width, _height)
        local lines = lines_of(facts)
        local ascent, descent = host.metrics(SIZE)
        local spacing = math.round(SIZE * 1.35)
        local widest = 0
        for _, line in lines do
            widest = math.max(widest, host.measure(line, SIZE))
        end
        local height = spacing * (#lines - 1) + ascent + descent
        host.fill(MARGIN, MARGIN, MARGIN * 3 + widest, MARGIN * 3 + height, GROUND)
        local baseline = MARGIN * 2 + ascent
        for _, line in lines do
            host.text(MARGIN * 2, baseline, line, SIZE, INK)
            baseline += spacing
        end
    end,
}
