-- The interface in the game's window: how things stand, in a panel at the
-- top left, which F2 hides and shows again; and the settings panel
-- (settings_panel.luau), which F1 or the gamepad's start button opens and
-- closes.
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

local host = require("@host")
local ui = require("./ui")
local settings_panel = require("./settings_panel")

local SIZE = 13

-- What the client last told the interface.
local facts: host.Facts = {}

-- A fact that is a number, if the client gave it; 0 if not.
local function number(name: string): number
    local value = facts[name]
    return if type(value) == "number" then value else 0
end

local function lines_of(): { string }
    local lines: { string } = {}
    if facts.fps ~= nil then
        table.insert(lines, string.format("frame %d   %.0f fps", number("frame"), number("fps")))
        table.insert(
            lines,
            string.format(
                "drawing %.1f ms: %.1f on the GPU, %.1f on the screen",
                number("drawing_ms"),
                number("gpu_ms"),
                number("screen_ms")
            )
        )
        table.insert(lines, string.format("a tick takes %.3f ms", number("tick_ms")))
    else
        table.insert(lines, string.format("frame %d", number("frame")))
    end
    local status = facts.status
    if type(status) == "table" then
        for _, line in status do
            table.insert(lines, line)
        end
    end
    return lines
end

local readout = ui.window({
    anchor = "top_left",
    input = false,
    margin = 6,
    pad = 6,
    ground = { 0.05, 0.06, 0.08, 0.72 },
    view = function(): ui.Node
        local column: ui.GroupProps = { gap = 0 }
        for _, line in lines_of() do
            table.insert(column, ui.text({ line, size = SIZE, color = { 0.88, 0.89, 0.86 } }))
        end
        return ui.column(column)
    end,
})
readout:open()

local entry: host.Entry = {
    frame = function(given: host.Facts, width: number, height: number)
        facts = given
        readout:refresh()
        settings_panel.frame()
        ui.frame(width, height)
    end,
    event = function(e: host.Event): boolean
        if (e.kind == "key_down" and e.name == "f1" and not e.repeated) or (e.kind == "pad_down" and e.name == "start") then
            settings_panel.toggle()
            return true
        end
        if e.kind == "key_down" and e.name == "f2" and not e.repeated then
            if readout:is_open() then
                readout:close()
            else
                readout:open()
            end
            return true
        end
        return ui.event(e)
    end,
}

return entry
